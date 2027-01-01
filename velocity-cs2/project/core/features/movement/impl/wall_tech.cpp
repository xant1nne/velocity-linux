#include <core/features/movement/air_model.hpp>
#include <core/features/movement/movement.hpp>
#include <core/features/movement/movement_feedback.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numbers>

namespace features::movement {
	namespace {
		constexpr float k_tick_f = 1.f / 64.f;
		constexpr float k_deg_to_rad = std::numbers::pi_v<float> / 180.f;
		constexpr float k_skin = 0.03125f;

		struct tech_context {
			air_rules air{ };
			air_player start{ };
			float view_yaw{ 0.f };
			bool use_subtick{ true };
		};

		bool build_tech_context( velocity::game::native_command& command,
			const velocity::game::command_layout& layout,
			const contact_path& path, std::uintptr_t context, tech_context& out )
		{
			if ( !command.message.m_base || !air_finite( path.origin ) || !air_finite( path.velocity ) ||
				 !air_finite( path.mins ) || !air_finite( path.maxs ) ||
				 !std::isfinite( path.gravity ) || path.gravity <= 0.f )
			{
				return false;
			}
			auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
			const auto raw_angles = reinterpret_cast<std::uintptr_t>( base.m_viewangles );
			if ( !raw_angles || memory::safe_read<std::uintptr_t>( raw_angles ) != layout.angles_vtable ) return false;
			const auto* va = base.viewangles( );
			if ( !va || !std::isfinite( va->y( ) ) ) return false;

			const auto cv = velocity::game::latest_convars( );
			out.view_yaw = va->y( );
			out.use_subtick = cv.subtick_movement_angles.value_or( true );
			out.air.mins = path.mins;
			out.air.maxs = { path.maxs.x, path.maxs.y, 72.f };
			out.air.gravity = path.gravity;
			out.air.standable_normal = path.standable_normal;
			out.air.air_wishspeed = ( cv.air_max_wishspeed && *cv.air_max_wishspeed > 0.f ) ? *cv.air_max_wishspeed : 30.f;
			out.air.air_accelerate = ( cv.air_acceleration && *cv.air_acceleration > 0.f ) ? *cv.air_acceleration : 12.f;
			out.air.max_speed = 250.f;

			out.start.origin = path.origin;
			out.start.velocity = path.velocity;
			out.start.ducked = path.maxs.z <= 55.f;
			out.start.friction = air_friction_of( out.start );
			out.start.remainder = 0.f;

			if ( context )
			{
				static thread_local std::optional<std::uint32_t> off_ms, off_maxspd, off_rem, off_fric, off_duck;
				if ( !off_ms ) off_ms = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pMovementServices" ) );
				if ( !off_maxspd ) off_maxspd = systems::schemas::try_lookup( "CPlayer_MovementServices", fnv1a::runtime_hash( "m_flMaxspeed" ) );
				if ( !off_rem ) off_rem = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_flAccumulatedJumpError" ) );
				if ( !off_fric ) off_fric = systems::schemas::try_lookup( "CPlayer_MovementServices_Humanoid", fnv1a::runtime_hash( "m_flSurfaceFriction" ) );
				if ( !off_duck ) off_duck = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_bDucked" ) );
				if ( off_ms )
				{
					if ( const auto ms = memory::safe_read<std::uintptr_t>( context + *off_ms ); ms && *ms )
					{
						if ( off_maxspd )
							if ( const auto v = memory::safe_read<float>( *ms + *off_maxspd ); v && std::isfinite( *v ) && *v > 0.f )
								out.air.max_speed = *v;
						if ( off_rem )
							if ( const auto v = memory::safe_read<float>( *ms + *off_rem ); v && std::isfinite( *v ) )
								out.start.remainder = *v;
						if ( off_fric )
							if ( const auto v = memory::safe_read<float>( *ms + *off_fric ); v && std::isfinite( *v ) && *v > 0.f )
								out.start.friction = *v;
						if ( off_duck )
							if ( const auto v = memory::safe_read<std::uint8_t>( *ms + *off_duck ); v && *v <= 1 )
								out.start.ducked = ( *v != 0 );
					}
				}
			}
			return true;
		}

		struct wall_probe {
			bool found{ false };
			float nx{ 0.f }, ny{ 0.f };
			float gap{ 100.f };
		};

		wall_probe find_nearby_wall( const air_rules& air, const air_player& start,
			contact_trace query, std::uintptr_t context, float max_dist )
		{
			wall_probe best{ };
			const math::vector3 maxs = air_hull_top( air, start.ducked );
			constexpr int k_rays = 8;
			for ( int i = 0; i < k_rays; ++i )
			{
				const float ang = float( i ) * ( 360.f / float( k_rays ) ) * k_deg_to_rad;
				const float dx = std::cos( ang ), dy = std::sin( ang );
				const math::vector3 end{ start.origin.x + dx * max_dist, start.origin.y + dy * max_dist, start.origin.z };
				const auto tr = query( start.origin, end, air.mins, maxs, context );
				if ( !tr || tr->all_solid || tr->fraction >= 1.f || std::fabs( tr->normal.z ) >= 0.25f ) continue;
				const float nlen = std::hypot( tr->normal.x, tr->normal.y );
				if ( nlen < 0.5f ) continue;
				const float dist = tr->fraction * max_dist;
				if ( !best.found || dist < best.gap )
				{
					best.found = true;
					best.nx = tr->normal.x / nlen;
					best.ny = tr->normal.y / nlen;
					best.gap = dist;
				}
			}
			return best;
		}
	} // namespace

	// Texturebug: while falling along a vertical wall, hover right inside the 1/32 skin band
	// and scan fine approach directions + subtick cuts to catch a wall seam and stop vertical fall.
	bool texturebug::on_create_move( velocity::game::native_command& command,
									 const velocity::game::command_layout& layout,
									 const velocity::game::command_functions& functions,
									 const contact_path& path, std::uint64_t /*physical_buttons*/,
									 contact_trace query, std::uintptr_t context,
									 const math::vector3& setup_base, const math::vector3& validate_base )
	{
		if ( !query || path.velocity.z > -10.f ) return false;
		tech_context tc{ };
		if ( !build_tech_context( command, layout, path, context, tc ) ) return false;

		const auto wall = find_nearby_wall( tc.air, tc.start, query, context, 3.0f );
		if ( !wall.found ) return false;

		const auto deadline = std::chrono::steady_clock::now( ) + std::chrono::microseconds( 1800 );
		air_player free_p = tc.start;
		air_free_tick( tc.air, free_p, 0.f, 0.f, 0.f );
		const float free_vz = free_p.velocity.z;
		const float stopped_window = 8.293f * ( tc.air.gravity / 800.f );

		const float wall_rad = std::atan2( -wall.nx, wall.ny );
		const float along_x = std::cos( wall_rad ), along_y = std::sin( wall_rad );
		const float side = ( along_x * tc.start.velocity.x + along_y * tc.start.velocity.y ) >= 0.f ? 1.f : -1.f;
		const float tx = along_x * side, ty = along_y * side;

		bool have_catch = false;
		float best_score = -1e9f;
		air_move_plan best_plan{ };
		float best_cut = 0.f;

		// Scan fine approach angles into the wall seam.
		constexpr std::array<float, 15> k_into_weights{
			0.02f, 0.05f, 0.10f, 0.16f, 0.24f, 0.35f, 0.50f, 0.70f, 0.90f, 1.0f,
			-0.05f, -0.15f, -0.30f, 0.08f, 0.12f
		};
		for ( float w_into : k_into_weights )
		{
			if ( std::chrono::steady_clock::now( ) >= deadline ) break;
			const float dx = tx - wall.nx * w_into;
			const float dy = ty - wall.ny * w_into;
			const float len = std::hypot( dx, dy );
			if ( len < 1e-4f ) continue;
			const float wx = dx / len, wy = dy / len;

			air_player p = tc.start;
			air_tick( tc.air, p, wx, wy, 1.f, query, context );
			if ( p.on_ground ) continue;

			const bool caught = ( p.velocity.z >= -stopped_window && p.velocity.z <= 2.f && p.velocity.z > free_vz + 4.f );
			if ( caught )
			{
				const float score = p.velocity.z * 2.f + std::hypot( p.velocity.x, p.velocity.y ) * 0.01f;
				if ( !have_catch || score > best_score )
				{
					have_catch = true;
					best_score = score;
					best_plan = air_make_plan( wx, wy, tc.view_yaw, 1.f );
					best_cut = 0.f;
				}
			}
		}

		// If no seam caught this tick, gently hover inside the skin band along the wall.
		if ( !have_catch )
		{
			const float desired_gap = k_skin * 0.85f;
			const float err = wall.gap - desired_gap;
			const float push_in = std::clamp( err * 2.0f, -0.35f, 0.55f );
			const float dx = tx - wall.nx * push_in;
			const float dy = ty - wall.ny * push_in;
			const float len = std::hypot( dx, dy );
			if ( len < 1e-4f ) return false;
			best_plan = air_make_plan( dx / len, dy / len, tc.view_yaw, 1.f );
		}
		else
		{
			feedback::report_hit( feedback::tech_kind::texturebug,
				std::hypot( tc.start.velocity.x, tc.start.velocity.y ), tc.start.velocity.z, 0.f, 1 );
		}

		return apply_air_move_plan( command, layout, functions, tc.view_yaw, best_plan, best_cut,
			setup_base, validate_base, tc.use_subtick );
	}

	// Risebug: while moving fast along a wall/slanted clip, scan push angles for upward lift
	// (vz > free_fall + 4 u/s or origin.z > free_fall + 0.06u) and emit the winning plan.
	bool risebug::on_create_move( velocity::game::native_command& command,
								  const velocity::game::command_layout& layout,
								  const velocity::game::command_functions& functions,
								  const contact_path& path, std::uint64_t /*physical_buttons*/,
								  contact_trace query, std::uintptr_t context,
								  const math::vector3& setup_base, const math::vector3& validate_base )
	{
		if ( !query || std::hypot( path.velocity.x, path.velocity.y ) < 35.f ) return false;
		tech_context tc{ };
		if ( !build_tech_context( command, layout, path, context, tc ) ) return false;

		const auto wall = find_nearby_wall( tc.air, tc.start, query, context, 3.0f );
		if ( !wall.found ) return false;

		const auto deadline = std::chrono::steady_clock::now( ) + std::chrono::microseconds( 1800 );
		air_player free_p = tc.start;
		air_free_tick( tc.air, free_p, 0.f, 0.f, 0.f );

		const float wall_rad = std::atan2( -wall.nx, wall.ny );
		const float along_x = std::cos( wall_rad ), along_y = std::sin( wall_rad );
		const float side = ( along_x * tc.start.velocity.x + along_y * tc.start.velocity.y ) >= 0.f ? 1.f : -1.f;
		const float tx = along_x * side, ty = along_y * side;

		bool found_lift = false;
		float best_lift = -1e9f;
		air_move_plan best_plan{ };

		constexpr std::array<float, 16> k_weights{
			0.05f, 0.12f, 0.22f, 0.35f, 0.50f, 0.70f, 0.90f, 1.15f,
			-0.05f, -0.15f, 0.08f, 0.18f, 0.28f, 0.42f, 0.60f, 0.80f
		};
		for ( float w : k_weights )
		{
			if ( std::chrono::steady_clock::now( ) >= deadline ) break;
			const float dx = tx - wall.nx * w;
			const float dy = ty - wall.ny * w;
			const float len = std::hypot( dx, dy );
			if ( len < 1e-4f ) continue;
			const float wx = dx / len, wy = dy / len;

			air_player p = tc.start;
			air_tick( tc.air, p, wx, wy, 1.f, query, context );
			if ( p.on_ground ) continue;

			const float dvz = p.velocity.z - free_p.velocity.z;
			const float dz = p.origin.z - free_p.origin.z;
			if ( ( dvz > 4.f && p.velocity.z > 0.f ) || dz > 0.06f )
			{
				const float score = dvz * 0.5f + dz * 20.f;
				if ( !found_lift || score > best_lift )
				{
					found_lift = true;
					best_lift = score;
					best_plan = air_make_plan( wx, wy, tc.view_yaw, 1.f );
				}
			}
		}

		if ( !found_lift ) return false;
		feedback::report_hit( feedback::tech_kind::risebug,
			std::hypot( tc.start.velocity.x, tc.start.velocity.y ), best_lift, 0.f, 1 );
		return apply_air_move_plan( command, layout, functions, tc.view_yaw, best_plan, 0.f,
			setup_base, validate_base, tc.use_subtick );
	}

	// Head Surf: probe overhead lip/slope within +12u above hull top and scan 16 push directions
	// via AirModel to hold vertical velocity above free-fall along the overhead edge.
	bool head_surf::on_create_move( velocity::game::native_command& command,
									const velocity::game::command_layout& layout,
									const velocity::game::command_functions& functions,
									const contact_path& path, std::uint64_t /*physical_buttons*/,
									contact_trace query, std::uintptr_t context,
									const math::vector3& setup_base, const math::vector3& validate_base )
	{
		if ( !query || path.velocity.z > 40.f ) return false;
		tech_context tc{ };
		if ( !build_tech_context( command, layout, path, context, tc ) ) return false;

		// Quick overhead probe: only engage if there is geometry within 12u above the player's head.
		const math::vector3 maxs = air_hull_top( tc.air, tc.start.ducked );
		const math::vector3 up_end{ tc.start.origin.x, tc.start.origin.y, tc.start.origin.z + 12.f };
		const auto head_tr = query( tc.start.origin, up_end, tc.air.mins, maxs, context );
		const bool has_ceiling = head_tr && !head_tr->all_solid && head_tr->fraction < 1.f;
		const auto wall = find_nearby_wall( tc.air, tc.start, query, context, 4.0f );
		if ( !has_ceiling && !wall.found ) return false;

		const auto deadline = std::chrono::steady_clock::now( ) + std::chrono::microseconds( 1800 );
		air_player free_p = tc.start;
		air_free_tick( tc.air, free_p, 0.f, 0.f, 0.f );

		bool found = false;
		float best_score = -1e9f;
		air_move_plan best_plan{ };

		for ( int i = 0; i < 16 && std::chrono::steady_clock::now( ) < deadline; ++i )
		{
			const float ang = float( i ) * ( 360.f / 16.f ) * k_deg_to_rad;
			const float wx = std::cos( ang ), wy = std::sin( ang );
			air_player p = tc.start;
			air_tick( tc.air, p, wx, wy, 1.f, query, context );
			if ( p.on_ground ) continue;

			const float dvz = p.velocity.z - free_p.velocity.z;
			const float dz = p.origin.z - free_p.origin.z;
			if ( dvz > 2.f && dz > 0.02f )
			{
				const float score = dvz + dz * 16.f + std::hypot( p.velocity.x, p.velocity.y ) * 0.01f;
				if ( !found || score > best_score )
				{
					found = true;
					best_score = score;
					best_plan = air_make_plan( wx, wy, tc.view_yaw, 1.f );
				}
			}
		}

		if ( !found ) return false;
		feedback::report_hit( feedback::tech_kind::headsurf,
			std::hypot( tc.start.velocity.x, tc.start.velocity.y ), best_score, 0.f, 1 );
		return apply_air_move_plan( command, layout, functions, tc.view_yaw, best_plan, 0.f,
			setup_base, validate_base, tc.use_subtick );
	}
} // namespace features::movement
