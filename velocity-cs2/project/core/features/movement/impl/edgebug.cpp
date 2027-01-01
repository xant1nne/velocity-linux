#include <core/features/movement/edge_route.hpp>
#include <core/features/movement/movement.hpp>
#include <core/settings.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>

namespace features::movement {
	namespace {
		constexpr double k_find_budget_ms = 3.5;
		constexpr double k_mend_budget_ms = 2.5;

		struct edge_assist_state {
			std::uintptr_t pawn{ 0 };
			int last_cmd{ -1 };
			bool active{ false };
			edge_route::way held{ };
			int found_cmd{ 0 };
			int until_cmd{ 0 };
			int first_dir{ 0 };
			bool follow_through{ false };
			edge_route::way follow_way{ };
			int last_yaw_cmd{ -1 };
			float last_yaw{ 0.f };
		};

		std::atomic<bool> g_eb_holding{ false };

		void apply_duck_hold( velocity::game::native_command& command,
			const velocity::game::command_layout& layout,
			const velocity::game::command_functions& functions,
			bool want_duck, bool clear_jump )
		{
			using namespace velocity::game;
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			auto* buttons = command_button_message( base, layout, functions );
			if ( !buttons ) return;

			std::array<proto::subtick_move_step, 4> steps{ };
			std::size_t count = 0;
			auto add = [ & ]( std::uint64_t btn, bool pressed, float when ) {
				auto& st = steps[ count++ ];
				st.set_button( btn );
				st.set_pressed( pressed );
				st.set_when( when );
			};
			add( 4ull, want_duck, 0.f );
			if ( clear_jump ) add( 2ull, false, 0.f );

			const std::uint64_t mask = clear_jump ? 6ull : 4ull;
			( void )replace_command_steps( base, layout, functions, mask, 0, std::span{ steps.data( ), count } );
			if ( want_duck ) command.buttons.value |= 4ull;
			else command.buttons.value &= ~4ull;
			if ( clear_jump ) command.buttons.value &= ~2ull;
			command.buttons.changed |= mask;
			command.buttons.scroll &= ~mask;
			buttons->set_buttonstate1( command.buttons.value );
			buttons->set_buttonstate2( command.buttons.changed );
			buttons->set_buttonstate3( command.buttons.scroll );
			base.m_has_bits.bits[ 0 ] |= 2;
		}

		bool build_own_way( edge_assist_state& st, int cmd_num, float view_yaw,
			std::uint64_t physical_buttons, float fwd, float left, edge_route::way& out )
		{
			const bool follows = ( st.last_yaw_cmd >= 0 && st.last_yaw_cmd + 1 == cmd_num );
			const float turn = follows ? air_wrap_yaw( view_yaw - st.last_yaw ) : 0.f;
			st.last_yaw_cmd = cmd_num;
			st.last_yaw = view_yaw;

			constexpr std::uint64_t k_move_keys = 8ull | 16ull | 512ull | 1024ull;
			if ( !( physical_buttons & k_move_keys ) || ( std::fabs( fwd ) < 0.01f && std::fabs( left ) < 0.01f ) )
			{
				return false;
			}
			const float rad = view_yaw * ( std::numbers::pi_v<float> / 180.f );
			const float c = std::cos( rad ), s = std::sin( rad );
			const float x = c * fwd - s * left;
			const float y = s * fwd + c * left;
			const float len = std::hypot( x, y );
			if ( len < 0.01f ) return false;

			out = edge_route::way{ };
			out.x = x / len;
			out.y = y / len;
			out.amount = 64.f;
			out.turn = std::clamp( turn, -6.f, 6.f );
			if ( out.turn == 0.f ) out.turn = 1e-4f;
			return true;
		}

		// Legacy single-tick edge-trace fallback when auto-steer is disabled.
		bool run_legacy_edgebug( velocity::game::native_command& command,
			const velocity::game::command_layout& layout,
			const velocity::game::command_functions& functions,
			const contact_path& path, int mode, int passes, bool include_jump,
			std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context )
		{
			using namespace velocity::game;
			mode = std::clamp( mode, 0, 4 );
			passes = std::clamp( passes, 1, 5 );
			const bool holding_jump = ( physical_buttons & 2 ) != 0;
			const bool holding_duck = ( physical_buttons & 4 ) != 0;
			const auto speed = std::hypot( path.velocity.x, path.velocity.y );
			if ( !std::isfinite( speed ) || ( mode == 2 && holding_jump ) || ( mode == 3 && speed <= 15 ) ||
				 ( mode == 4 && ( speed <= 25 || path.velocity.z >= -100 ) ) )
			{
				return false;
			}
			const auto trace = [ & ]( const math::vector3& start, const math::vector3& end ) {
				auto result = query( start, end, path.mins, path.maxs, context );
				if ( !result || result->all_solid || !std::isfinite( result->fraction ) || result->fraction < 0 ||
					 result->fraction > 1 || !air_finite( result->end ) || !air_finite( result->normal ) ||
					 result->normal.length_sqr( ) > 1.01f )
				{
					return std::optional<trace_result>{ };
				}
				return result;
			};
			auto end = path.origin + path.velocity * ( 1.f / 64.f );
			end.z -= .5f * path.gravity / ( 64.f * 64.f ) + 2.f;
			const auto result = trace( path.origin, end );
			if ( !result || result->fraction <= 0 || result->fraction >= 1 || result->normal.z < path.standable_normal ||
				 ( result->normal.z < .98f &&
				   path.velocity.x * result->normal.x + path.velocity.y * result->normal.y < 0 ) )
			{
				return false;
			}
			const math::vector2 perp =
				speed > .01f ? math::vector2{ -path.velocity.y / speed, path.velocity.x / speed } : math::vector2{ 1, 0 };
			const auto distance = std::max( 14.f, std::max( std::abs( path.maxs.x ), std::abs( path.maxs.y ) ) * 1.25f );
			bool support[ 2 ]{ };
			for ( int side = 0; side < 2; ++side )
			{
				auto start = result->end;
				const auto sign = side == 0 ? -1.f : 1.f;
				start.x += perp.x * distance * sign;
				start.y += perp.y * distance * sign;
				start.z += 2;
				auto bottom = start;
				bottom.z -= 6;
				const auto ground = trace( start, bottom );
				if ( !ground ) return false;
				support[ side ] = ground->fraction > 0 && ground->fraction < 1 && ground->normal.z >= path.standable_normal;
			}
			if ( support[ 0 ] && support[ 1 ] ) return false;

			const auto when = std::clamp( result->fraction, .001f, .99f );
			const auto segment = when / float( passes );
			std::array<proto::subtick_move_step, 12> steps{ };
			std::size_t count = 0;
			const auto add = [ & ]( std::uint64_t button, bool pressed, float at ) {
				auto& step = steps[ count++ ];
				step.set_button( button );
				step.set_pressed( pressed );
				step.set_when( at );
			};
			for ( int pass = 0; pass < passes; ++pass )
			{
				add( 4, true, segment * float( pass ) );
				add( 4, pass == passes - 1 && holding_duck, segment * float( pass + 1 ) );
			}
			if ( include_jump && holding_jump )
			{
				add( 2, false, 0.f );
				add( 2, true, when );
			}
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			auto* buttons = command_button_message( base, layout, functions );
			const std::uint64_t mask = include_jump && holding_jump ? 6 : 4;
			if ( !buttons || !replace_command_steps( base, layout, functions, mask, 0, std::span{ steps.data( ), count } ) )
			{
				return false;
			}
			command.buttons.value = ( command.buttons.value & ~mask ) | ( physical_buttons & mask );
			command.buttons.changed |= mask;
			command.buttons.scroll &= ~mask;
			buttons->set_buttonstate1( command.buttons.value );
			buttons->set_buttonstate2( command.buttons.changed );
			buttons->set_buttonstate3( command.buttons.scroll );
			base.m_has_bits.bits[ 0 ] |= 2;
			return true;
		}
	} // namespace

	bool edgebug::holds_lock( ) noexcept
	{
		return g_eb_holding.load( std::memory_order_relaxed );
	}

	bool edgebug::on_create_move( velocity::game::native_command& command,
								  const velocity::game::command_layout& layout,
								  const velocity::game::command_functions& functions,
								  const contact_path& path, int mode, int passes, bool include_jump,
								  std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context,
								  const math::vector3& setup_base, const math::vector3& validate_base )
	{
		using namespace velocity::game;
		static edge_assist_state st{ };
		auto drop = [ & ]( ) -> bool {
			st.active = false;
			st.follow_through = false;
			g_eb_holding.store( false, std::memory_order_relaxed );
			return false;
		};

		if ( !command.message.m_base || !query || !air_finite( path.origin ) || !air_finite( path.velocity ) ||
			 !air_finite( path.mins ) || !air_finite( path.maxs ) || path.mins.x > path.maxs.x ||
			 path.mins.y > path.maxs.y || path.mins.z > path.maxs.z || !std::isfinite( path.gravity ) ||
			 path.gravity <= 0.f || !std::isfinite( path.standable_normal ) || path.standable_normal < 0.f ||
			 path.standable_normal > 1.f )
		{
			return drop( );
		}

		const auto& mcfg = settings::g_movement;
		if ( !mcfg.edgebug_steer.value )
		{
			( void )drop( );
			const bool hit = run_legacy_edgebug( command, layout, functions, path, mode, passes, include_jump,
				physical_buttons, query, context );
			g_eb_holding.store( hit, std::memory_order_relaxed );
			return hit;
		}

		const bool continuous = ( context == st.pawn && command.number - st.last_cmd == 1 );
		if ( !continuous ) ( void )drop( );
		st.pawn = context;
		st.last_cmd = command.number;

		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		const auto raw_angles = reinterpret_cast<std::uintptr_t>( base.m_viewangles );
		if ( !raw_angles || memory::safe_read<std::uintptr_t>( raw_angles ) != layout.angles_vtable )
		{
			return drop( );
		}
		const auto* va = base.viewangles( );
		if ( !va || !std::isfinite( va->y( ) ) ) return drop( );
		const float view_yaw = va->y( );

		const auto cv = velocity::game::latest_convars( );
		edge_route::search sc{ };
		sc.query = query;
		sc.context = context;
		sc.air.mins = path.mins;
		sc.air.maxs = { path.maxs.x, path.maxs.y, 72.f };
		sc.air.gravity = path.gravity;
		sc.air.standable_normal = path.standable_normal;
		sc.air.air_wishspeed = ( cv.air_max_wishspeed && *cv.air_max_wishspeed > 0.f ) ? *cv.air_max_wishspeed : 30.f;
		sc.air.air_accelerate = ( cv.air_acceleration && *cv.air_acceleration > 0.f ) ? *cv.air_acceleration : 12.f;
		sc.air.max_speed = 250.f;
		sc.start.origin = path.origin;
		sc.start.velocity = path.velocity;
		sc.start.ducked = path.maxs.z <= 55.f;
		sc.start.friction = air_friction_of( sc.start );
		sc.start.remainder = 0.f;
		sc.ref_yaw = view_yaw;
		sc.fov_deg = std::clamp( mcfg.edgebug_fov.value, 15.f, 180.f );

		float duck_speed = 8.f;
		if ( context )
		{
			static thread_local std::optional<std::uint32_t> off_ms, off_maxspd, off_rem, off_fric, off_duck, off_ds;
			if ( !off_ms ) off_ms = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pMovementServices" ) );
			if ( !off_maxspd ) off_maxspd = systems::schemas::try_lookup( "CPlayer_MovementServices", fnv1a::runtime_hash( "m_flMaxspeed" ) );
			if ( !off_rem ) off_rem = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_flAccumulatedJumpError" ) );
			if ( !off_fric ) off_fric = systems::schemas::try_lookup( "CPlayer_MovementServices_Humanoid", fnv1a::runtime_hash( "m_flSurfaceFriction" ) );
			if ( !off_duck ) off_duck = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_bDucked" ) );
			if ( !off_ds ) off_ds = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_flDuckSpeed" ) );
			if ( off_ms )
			{
				if ( const auto ms = memory::safe_read<std::uintptr_t>( context + *off_ms ); ms && *ms )
				{
					if ( off_maxspd )
						if ( const auto v = memory::safe_read<float>( *ms + *off_maxspd ); v && std::isfinite( *v ) && *v > 0.f )
							sc.air.max_speed = *v;
					if ( off_rem )
						if ( const auto v = memory::safe_read<float>( *ms + *off_rem ); v && std::isfinite( *v ) )
							sc.start.remainder = *v;
					if ( off_fric )
						if ( const auto v = memory::safe_read<float>( *ms + *off_fric ); v && std::isfinite( *v ) && *v > 0.f )
							sc.start.friction = *v;
					if ( off_duck )
						if ( const auto v = memory::safe_read<std::uint8_t>( *ms + *off_duck ); v && *v <= 1 )
							sc.start.ducked = ( *v != 0 );
					if ( off_ds )
						if ( const auto v = memory::safe_read<float>( *ms + *off_ds ); v && std::isfinite( *v ) )
							duck_speed = *v;
				}
			}
		}

		const bool use_subtick = cv.subtick_movement_angles.value_or( true );
		auto emit_way = [ & ]( const edge_route::way& w ) -> bool {
			apply_duck_hold( command, layout, functions, w.duck, true );
			float px = 0.f, py = 0.f;
			const bool pressed = edge_route::push_dir( sc.air, sc.start, w, 1, px, py );
			const air_move_plan plan = air_make_plan( px, py, view_yaw, pressed ? 1.f : 0.f );
			return apply_air_move_plan( command, layout, functions, view_yaw, plan, 0.f,
				setup_base, validate_base, use_subtick );
		};

		// Follow-through tick right after an edgebug hit so the player glides cleanly off the ledge.
		if ( st.follow_through )
		{
			st.follow_through = false;
			const float window = edge_route::k_stopped_window * ( sc.air.gravity / 800.f );
			if ( path.velocity.z <= 0.f && path.velocity.z >= -window )
			{
				g_eb_holding.store( true, std::memory_order_relaxed );
				return emit_way( st.follow_way );
			}
		}

		const int max_ticks = std::clamp( mcfg.edgebug_ticks.value, 8, 64 );
		const int lock_ticks = std::clamp( mcfg.edgebug_lock_ticks.value, 1, 64 );
		const auto now = std::chrono::steady_clock::now( );

		edge_route::way own{ };
		const bool have_own = build_own_way( st, command.number, view_yaw, physical_buttons,
			base.forwardmove( ), base.leftmove( ), own );

		bool found = false;
		edge_route::way best_way{ };
		edge_route::outcome best_out{ };

		if ( st.active )
		{
			const int rem = std::max( st.until_cmd - command.number, 0 );
			sc.ticks = std::min( rem + 4, 64 );
			sc.deadline = now + std::chrono::microseconds( int( k_mend_budget_ms * 1000.0 ) );
			st.held = edge_route::after( st.held );
			found = edge_route::mend( sc, st.held, best_way, best_out );
		}

		if ( !found )
		{
			sc.ticks = max_ticks;
			sc.deadline = now + std::chrono::microseconds( int( ( k_find_budget_ms + ( st.active ? 1.5 : 0.0 ) ) * 1000.0 ) );

			edge_route::way plain[ 4 ]{ };
			int count = 0;
			if ( have_own )
			{
				plain[ count ] = own;
				plain[ count++ ].duck = sc.start.ducked;
			}
			plain[ count ] = edge_route::way{ };
			plain[ count++ ].duck = false;
			if ( sc.start.ducked || duck_speed >= 1.5f )
			{
				plain[ count ] = edge_route::way{ };
				plain[ count++ ].duck = true;
			}
			if ( have_own && sc.start.ducked )
			{
				plain[ count ] = own;
				plain[ count++ ].duck = false;
			}

			found = edge_route::find( sc, plain, count, st.first_dir, best_way, best_out );
			st.first_dir = ( st.first_dir + 5 ) % edge_route::k_directions;
		}

		if ( !found )
		{
			return drop( );
		}

		// If the player's own strafe already hits it far ahead, wait until within lock_ticks.
		if ( best_way.turn != 0.f && best_out.tick > lock_ticks )
		{
			return drop( );
		}

		if ( !st.active )
		{
			st.active = true;
			st.found_cmd = command.number;
		}
		st.held = best_way;
		st.until_cmd = command.number + best_out.tick - 1;
		if ( best_out.tick <= 1 )
		{
			st.follow_through = true;
			st.follow_way = edge_route::after( best_way );
			st.active = false;
		}

		g_eb_holding.store( true, std::memory_order_relaxed );
		return emit_way( best_way );
	}
} // namespace features::movement
