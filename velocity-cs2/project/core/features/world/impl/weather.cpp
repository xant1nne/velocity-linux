
// ================================================================================
// Бот с сурсами: @imguisource_bot
// Основной канал (ImGui Source): @ImGui_Source_FIXNEY
// Дополнительный канал (shit src 🧨): @il2cpp_src
// ================================================================================

#include <core/features/world/world.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/settings.hpp>
#include <core/systems/particles.hpp>
#include <core/systems/view.hpp>
#include <external/xdraw/xdraw.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <utilities/addresses/particle_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
namespace features::world {
	namespace {
		using set_control_fn = bool ( * )( std::uintptr_t, unsigned, int, const math::vector3*, float );

		// Shared with the snow and rain particle graphs. CP 2 carries the
		// emission rate and number of valid positions in the following points.
		constexpr int precipitation_input = 2;
		constexpr int first_precipitation_point = 3;
		constexpr int precipitation_grid_side = 7;

		std::optional<std::uintptr_t> particle_entry( std::uintptr_t manager, unsigned index )
		{
			const auto* binding = systems::particles::current_bindings( );
			if ( !binding ) return std::nullopt;
			const auto count = memory::safe_read<int>( manager + binding->list_count );
			const auto list = memory::safe_read<std::uintptr_t>( manager + binding->list_data );
			if ( !count || !list || *count < 0 || *count > 4096 || ( *count && !*list ) )
			{
				return std::nullopt;
			}
			for ( int i = 0; i < *count; ++i )
			{
				const auto entry = memory::safe_read<std::uintptr_t>( *list + i * 8 );
				const auto identity = entry && *entry ? memory::safe_read<unsigned>( *entry + binding->entry_index ) : std::nullopt;
				if ( !identity )
				{
					return std::nullopt;
				}
				if ( *identity == index )
				{
					return *entry;
				}
			}
			return 0;
		}
		std::uintptr_t particle_object( std::uintptr_t manager, unsigned index )
		{
			const auto entry = particle_entry( manager, index ).value_or( 0 );
			const auto* binding = systems::particles::current_bindings( );
			return entry && binding ? memory::safe_read<std::uintptr_t>( entry + binding->entry_object ).value_or( 0 ) : 0;
		}
	} // namespace
	bool weather::valid( const weather_options& options )
	{
		const auto finite = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
		};
		return options.pawn && options.pawn < 0xfffffffe && options.type >= 0 && options.type <= 2 &&
			   std::isfinite( options.strength ) && std::isfinite( options.direction ) &&
			   std::isfinite( options.turbulence ) && std::isfinite( options.time ) &&
			   std::isfinite( options.round_start ) && finite( options.origin ) && finite( options.color ) &&
			   options.color.x >= 0 && options.color.x <= 255 && options.color.y >= 0 && options.color.y <= 255 &&
			   options.color.z >= 0 && options.color.z <= 255;
	}
	particle_transform weather::wind_transform( const weather_options& options, double seconds )
	{
		particle_transform result{ options.origin };
		if ( !valid( options ) || !std::isfinite( seconds ) || options.type != 1 || !options.wind )
		{
			return result;
		}
		const auto direction = std::remainder( options.direction, 360.f ) * ( std::numbers::pi_v<float> / 180.f );
		const auto strength = std::clamp( options.strength / 5.f, 0.f, 1.f );
		const auto turbulence = std::clamp( options.turbulence / 5.f, 0.f, 1.f );
		float vx = strength * std::cos( direction ), vy = strength * std::sin( direction );
		if ( turbulence > 0 )
		{
			const auto time = seconds * .6;
			const auto noise_x = float( .60 * std::sin( time * .90 + .3 ) + .30 * std::sin( time * 2.30 + 1.7 ) +
										.15 * std::sin( time * 5.10 + 4.2 ) );
			const auto noise_y = float( .60 * std::sin( time * 1.10 + 2.0 ) + .30 * std::sin( time * 2.70 + .5 ) +
										.15 * std::sin( time * 4.60 + 3.1 ) );
			vx += turbulence * .9f * noise_x;
			vy += turbulence * .9f * noise_y;
		}
		const auto tilt = std::min( std::hypot( vx, vy ), 1.f ) * 80.f * ( std::numbers::pi_v<float> / 180.f );
		const auto heading = vx != 0 || vy != 0 ? std::atan2( vy, vx ) : 0.f;
		const auto sine = std::sin( tilt * .5f );
		result.rotation = { std::sin( heading ) * sine, -std::cos( heading ) * sine, 0, std::cos( tilt * .5f ) };
		return result;
	}
	void weather::update( weather_options options )
	{
		if ( !m_pending.load( std::memory_order_acquire ) )
		{
			options.enabled &= valid( options );
			m_pending_options = options;
			m_pending.store( true, std::memory_order_release );
		}
	}
	bool weather::update_precipitation( std::uintptr_t pawn, std::chrono::steady_clock::time_point now )
	{
		if ( now < m_next_precipitation_sample ) return true;
		m_next_precipitation_sample = now + std::chrono::milliseconds( 250 );

		const auto* binding = systems::particles::current_bindings( );
		if ( !binding ) return false;
		const auto control = reinterpret_cast<set_control_fn>( binding->control );
		const auto backend = velocity::game::acquire_trace_backend( );
		velocity::game::trace_line_batch batch;
		int exposed = 0;
		if ( backend && velocity::game::prepare_trace_line_batch( batch, *backend, pawn, 0x1c3003, 4 ) )
		{
			const auto jitter = [this] {
				m_precipitation_random = m_precipitation_random * 1664525u + 1013904223u;
				return float( m_precipitation_random >> 16 ) * ( 1.f / 65536.f );
			};
			constexpr float spacing = 145.f;
			constexpr int half_grid = precipitation_grid_side / 2;
			for ( int y = -half_grid; y <= half_grid; ++y )
			{
				for ( int x = -half_grid; x <= half_grid; ++x )
				{
					const auto probe = m_options.origin +
						math::vector3{ ( float( x ) + jitter() - .5f ) * spacing,
									   ( float( y ) + jitter() - .5f ) * spacing, 68.f };
					const auto sky = velocity::game::execute_trace_line_batch( batch, probe, probe + math::vector3{ 0, 0, 1024.f } );
					if ( !sky || sky->hit || sky->all_solid ) continue;
					const auto position = probe + math::vector3{ 0, 0, 80.f + 155.f * jitter() };
					if ( !control( m_manager, m_effect_index, first_precipitation_point + exposed, &position, 0.f ) )
						return false;
					++exposed;
				}
			}
		}
		constexpr float sample_count = precipitation_grid_side * precipitation_grid_side;
		const float full_rate = m_options.type == 1 ? 380.f : 205.f;
		const math::vector3 input{ full_rate * float( exposed ) / sample_count, float( exposed ), 0.f };
		return control( m_manager, m_effect_index, precipitation_input, &input, 0.f );
	}
	void weather::release( )
	{
		const auto* binding = systems::particles::current_bindings( );
		const auto base = binding ? binding->client : 0;
		const auto manager_value = binding ? memory::safe_read<std::uintptr_t>( binding->manager_storage ) : std::nullopt;
		const auto manager = manager_value.value_or( 0 );
		if ( m_effect_index != 0xffffffff && base == m_client && manager == m_manager && manager &&
			 memory::safe_read<std::uintptr_t>( manager ) == binding->manager_vtable )
		{
			const auto entry = particle_entry( manager, m_effect_index );
			const auto object = entry && *entry ? memory::safe_read<std::uintptr_t>( *entry + binding->entry_object ) : std::nullopt;
			if ( object && ( *object == m_object || !*object ) )
			{
				reinterpret_cast<void ( * )( std::uintptr_t, unsigned, bool, bool )>( binding->destroy )( manager, m_effect_index, true, true );
			}
		}
		m_effect_index = 0xffffffff;
		m_object = 0;
		m_next_precipitation_sample = { };
	}
	void weather::on_frame_stage_notify( )
	{
		const auto now = std::chrono::steady_clock::now( );
		if ( m_pending.load( std::memory_order_acquire ) )
		{
			m_options = m_pending_options;
			m_updated = now;
			m_pending.store( false, std::memory_order_release );
		}
		const auto* binding = systems::particles::current_bindings( );
		const auto base = binding ? binding->client : 0;
		const auto manager = binding ? memory::safe_read<std::uintptr_t>( binding->manager_storage ).value_or( 0 ) : 0;
		const bool ready =
			base && manager &&
			memory::safe_read<std::uintptr_t>( manager ) == binding->manager_vtable;
		const bool requested = ready && m_options.enabled && now - m_updated < std::chrono::milliseconds( 250 );
		const auto entities = requested ? velocity::game::runtime_entities( ) : std::nullopt;
		const auto* player = velocity::game::current_player_bindings( );
		const auto pawn = entities ? entities->by_handle( m_options.pawn ) : std::nullopt;
		const bool enabled = pawn && player && memory::safe_read<std::uintptr_t>( pawn->object ) == player->pawn_vtable;
		if ( m_effect_index != 0xffffffff &&
			 ( !enabled || base != m_client || manager != m_manager || m_options.type != m_last_particle_type ||
			   m_options.pawn != m_last_pawn || m_options.round_start != m_last_round_start_time ||
			   m_options.time < m_last_time || particle_object( manager, m_effect_index ) != m_object ) )
		{
			release( );
		}
		bool accepted = !enabled;
		if ( enabled && ( m_effect_index != 0xffffffff || now >= m_retry ) )
		{
			if ( m_effect_index == 0xffffffff )
			{
				static constexpr const char* paths[]{ "particles/embedded/snow.vpcf", "particles/rain_fx/rain_volume.vpcf",
													  "particles/embedded/stars.vpcf" };
				m_client = base;
				m_manager = manager;
				m_effect_index = reinterpret_cast<unsigned ( * )( void*, const char*, int, void* )>(
					binding->create )( nullptr, paths[ m_options.type ], 8, nullptr );
				m_object = particle_object( manager, m_effect_index );
				m_last_particle_type = m_options.type;
				m_last_pawn = m_options.pawn;
				m_last_round_start_time = m_options.round_start;
			}
			m_last_time = m_options.time;
			if ( m_object &&
				 memory::safe_read<std::uintptr_t>( m_object ) == binding->effect_vtable )
			{
				const auto control = reinterpret_cast<set_control_fn>( binding->control );
				if ( m_options.type == 1 && m_options.wind )
				{
					const auto transform =
						wind_transform( m_options, std::chrono::duration<double>( now.time_since_epoch( ) ).count( ) );
					accepted =
						reinterpret_cast<bool ( * )( std::uintptr_t, unsigned, int, const particle_transform*, float )>(
							binding->transform )( manager, m_effect_index, 0, &transform, 0.f );
				}
				else
				{
					accepted = control( manager, m_effect_index, 0, &m_options.origin, 0.f );
				}
				accepted &= control( manager, m_effect_index, 1, &m_options.color, 0.f );
				if ( accepted && m_options.type != 2 )
					accepted = update_precipitation( pawn->object, now );
			}
			if ( !accepted )
			{
				release( );
				m_retry = now + std::chrono::seconds( 1 );
			}
		}
	}

	void weather::on_render( xdraw::draw_list& list )
	{
		const auto [ sw, sh ] = xdraw::viewport_size( );
		if ( sw < 64.0f || sh < 64.0f ) return;

		const auto opts = m_pending_options;
		const auto& wcfg = settings::g_world.m_weather;
		const bool want_precip = opts.enabled && valid( opts );
		const bool want_lightning = wcfg.storm_flash.value;
		if ( ( !want_precip && !want_lightning ) || !velocity::game::visual_camera.valid )
		{
			return;
		}
		const float density = std::clamp( wcfg.density.value, 0.2f, 2.0f );
		const float p_size = std::clamp( wcfg.particle_size.value, 0.4f, 2.5f );
		const float p_speed = std::clamp( wcfg.fall_speed.value, 0.3f, 2.5f );

		struct mote {
			float ox, oy, oz, speed, size, phase;
		};
		static std::array<mote, 400> motes{};
		static bool init{ false };
		if ( !init )
		{
			std::uint32_t rng = 0x77e47e7u;
			const auto rf = [&]() {
				rng = rng * 1664525u + 1013904223u;
				return static_cast<float>( ( rng >> 8 ) & 0xffffu ) / 65535.0f;
			};
			for ( auto& m : motes )
			{
				m.ox = ( rf( ) - 0.5f ) * 1150.0f;
				m.oy = ( rf( ) - 0.5f ) * 1150.0f;
				m.oz = rf( ) * 540.0f;
				m.speed = 0.65f + rf( ) * 0.85f;
				m.size = 1.0f + rf( ) * 2.2f;
				m.phase = rf( ) * 6.283185f;
			}
			init = true;
		}

		const float dt = std::clamp( xdraw::delta_time( ), 0.0f, 0.05f );
		static float sim_time{ 0.0f };
		sim_time += dt;

		const auto r = static_cast<std::uint8_t>( std::clamp( opts.color.x, 0.0f, 255.0f ) );
		const auto g = static_cast<std::uint8_t>( std::clamp( opts.color.y, 0.0f, 255.0f ) );
		const auto b = static_cast<std::uint8_t>( std::clamp( opts.color.z, 0.0f, 255.0f ) );
		// NL-style 3-octave wind gusts with turbulence
		const float wind_dir = opts.direction * ( std::numbers::pi_v<float> / 180.0f );
		float wind_x = 0.0f, wind_y = 0.0f;
		if ( opts.wind )
		{
			const float str = std::clamp( opts.strength / 5.0f, 0.0f, 2.0f );
			const float gusts = std::clamp( opts.turbulence / 5.0f, 0.0f, 1.0f );
			wind_x = str * std::cos( wind_dir );
			wind_y = str * std::sin( wind_dir );
			if ( gusts > 0.0f )
			{
				const float gt = sim_time * 0.6f;
				wind_x += gusts * 0.9f * ( 0.6f * std::sin( gt * 0.9f + 0.3f ) + 0.3f * std::sin( gt * 2.3f + 1.7f ) + 0.15f * std::sin( gt * 5.1f + 4.2f ) );
				wind_y += gusts * 0.9f * ( 0.6f * std::sin( gt * 1.1f + 2.0f ) + 0.3f * std::sin( gt * 2.7f + 0.5f ) + 0.15f * std::sin( gt * 4.6f + 3.1f ) );
			}
		}
		const float wx_v = opts.wind ? wind_x * 140.0f : std::cos( wind_dir ) * 12.0f;
		const float wy_v = opts.wind ? wind_y * 140.0f : std::sin( wind_dir ) * 12.0f;
		const auto cam_origin = velocity::game::visual_camera.origin;
		auto& glow = xdraw::get_glow( );

		const auto wrap = []( float v, float span ) {
			float res = std::fmod( v + span * 0.5f, span );
			if ( res < 0.0f ) res += span;
			return res - span * 0.5f;
		};

		const std::size_t active_count = std::clamp<std::size_t>(
			static_cast<std::size_t>( 220.0f * density ), 40, motes.size( ) );

		if ( want_precip && opts.type == 0 ) // Snow: delicate crystalline 3D flakes with bokeh halo & gentle sparkle
		{
			for ( std::size_t i = 0; i < active_count; ++i )
			{
				const auto& m = motes[ i ];
				const float fall = sim_time * 36.0f * m.speed * p_speed;
				const float sway_x = std::sin( sim_time * 1.15f + m.phase ) * ( 18.0f + opts.turbulence * 9.0f ) +
									 std::cos( sim_time * 2.6f + m.phase * 1.9f ) * 6.0f;
				const float sway_y = std::cos( sim_time * 1.05f + m.phase * 1.4f ) * ( 16.0f + opts.turbulence * 7.5f );
				const math::vector3 pos{
					cam_origin.x + wrap( m.ox + wx_v * sim_time * 0.35f + sway_x - cam_origin.x, 1200.0f ),
					cam_origin.y + wrap( m.oy + wy_v * sim_time * 0.35f + sway_y - cam_origin.y, 1200.0f ),
					cam_origin.z - 120.0f + std::fmod( std::fmod( m.oz - fall, 560.0f ) + 560.0f, 560.0f )
				};
				const auto p = velocity::game::visual_camera.project( pos );
				if ( !velocity::game::camera_frame::projection_valid( p ) ) continue;
				const float dist = ( pos - cam_origin ).length( );
				if ( dist < 36.0f || dist > 880.0f ) continue;
				const float near_fade = std::clamp( ( dist - 36.0f ) / 64.0f, 0.0f, 1.0f );
				const float far_fade = 1.0f - std::clamp( ( dist - 220.0f ) / 660.0f, 0.0f, 1.0f );
				const float glint = 0.72f + 0.28f * std::sin( sim_time * 3.2f + m.phase * 2.3f );
				const float rad = std::clamp( ( 0.65f + m.size * 0.62f ) * p_size * ( 170.0f / dist ), 0.65f, 4.2f );
				const auto a = static_cast<std::uint8_t>( 215.0f * near_fade * far_fade * glint );
				if ( a < 10 ) continue;
				// Soft translucent bokeh halo + icy crystal core
				glow.circle_filled( p.x, p.y, rad * 2.2f, xdraw::color{ r, g, b, static_cast<std::uint8_t>( a * 0.24f ) } );
				list.circle_filled( p.x, p.y, rad, xdraw::color{
					static_cast<std::uint8_t>( std::min( 255, int( r ) + 20 ) ),
					static_cast<std::uint8_t>( std::min( 255, int( g ) + 24 ) ),
					static_cast<std::uint8_t>( std::min( 255, int( b ) + 30 ) ),
					static_cast<std::uint8_t>( a * 0.85f ) } );
				list.circle_filled( p.x, p.y, rad * 0.48f, xdraw::color{ 255, 255, 255, a } );
				// Delicate 4-point ice crystal cross on close bright flakes
				if ( rad > 1.9f )
				{
					const float arm = rad * 1.45f;
					const auto ca = static_cast<std::uint8_t>( a * 0.55f );
					list.line( p.x - arm, p.y, p.x + arm, p.y, xdraw::color{ 255, 255, 255, ca }, 0.85f );
					list.line( p.x, p.y - arm, p.x, p.y + arm, xdraw::color{ 255, 255, 255, ca }, 0.85f );
				}
			}
		}
		else if ( want_precip && opts.type == 2 ) // Stars: crisp high-sky 4-point diamond stars + occasional shooting stars
		{
			const std::size_t star_count = std::clamp<std::size_t>(
				static_cast<std::size_t>( 160.0f * density ), 40, motes.size( ) );
			for ( std::size_t i = 0; i < star_count; ++i )
			{
				const auto& m = motes[ i ];
				const float twinkle = 0.35f + 0.65f * std::pow( 0.5f + 0.5f * std::sin( sim_time * ( 1.4f + m.speed * 1.6f * p_speed ) + m.phase ), 2.0f );
				const math::vector3 pos{
					cam_origin.x + m.ox * 2.8f,
					cam_origin.y + m.oy * 2.8f,
					cam_origin.z + 420.0f + m.oz * 1.6f
				};
				const auto p = velocity::game::visual_camera.project( pos );
				if ( !velocity::game::camera_frame::projection_valid( p ) ) continue;
				const auto a = static_cast<std::uint8_t>( 235.0f * twinkle );
				if ( a < 14 ) continue;
				// Subtle celestial color variation blended with user weather color
				const int tint_sel = static_cast<int>( i % 3 );
				const std::uint8_t sr = static_cast<std::uint8_t>( std::min( 255, int( r ) * 3 / 4 + ( tint_sel == 0 ? 64 : tint_sel == 1 ? 48 : 60 ) ) );
				const std::uint8_t sg = static_cast<std::uint8_t>( std::min( 255, int( g ) * 3 / 4 + ( tint_sel == 0 ? 60 : tint_sel == 1 ? 58 : 56 ) ) );
				const std::uint8_t sb = static_cast<std::uint8_t>( std::min( 255, int( b ) * 3 / 4 + ( tint_sel == 0 ? 52 : tint_sel == 1 ? 64 : 64 ) ) );
				const float rad = std::clamp( ( 0.6f + m.size * 0.45f ) * p_size, 0.5f, 2.6f );
				glow.circle_filled( p.x, p.y, rad * 2.8f, xdraw::color{ sr, sg, sb, static_cast<std::uint8_t>( a * 0.32f ) } );
				list.circle_filled( p.x, p.y, rad * 0.65f, xdraw::color{ 255, 255, 255, a } );
				if ( rad > 1.15f )
				{
					const float spike = rad * ( 2.2f + 0.9f * twinkle );
					const auto sa = static_cast<std::uint8_t>( a * 0.72f );
					list.line( p.x - spike, p.y, p.x + spike, p.y, xdraw::color{ sr, sg, sb, sa }, 0.85f );
					list.line( p.x, p.y - spike, p.x, p.y + spike, xdraw::color{ sr, sg, sb, sa }, 0.85f );
				}
			}
			// Occasional shooting star streaking across high sky
			const float meteor_cycle = std::fmod( sim_time, 5.5f );
			if ( meteor_cycle < 0.75f )
			{
				const int idx = static_cast<int>( sim_time / 5.5f );
				const float ang = static_cast<float>( ( idx * 137 ) % 360 ) * ( std::numbers::pi_v<float> / 180.0f );
				const float mp = meteor_cycle / 0.75f;
				const float mf = std::sin( mp * std::numbers::pi_v<float> );
				const math::vector3 dir{ std::cos( ang ), std::sin( ang ), -0.28f };
				const math::vector3 base_pos{
					cam_origin.x + std::cos( ang + 1.2f ) * 1100.0f,
					cam_origin.y + std::sin( ang + 1.2f ) * 1100.0f,
					cam_origin.z + 780.0f
				};
				const math::vector3 head = base_pos + dir * ( mp * 950.0f );
				const math::vector3 tail = base_pos + dir * ( std::max( 0.0f, mp - 0.16f ) * 950.0f );
				const auto ph = velocity::game::visual_camera.project( head );
				const auto pt = velocity::game::visual_camera.project( tail );
				if ( velocity::game::camera_frame::projection_valid( ph ) &&
					 velocity::game::camera_frame::projection_valid( pt ) )
				{
					const float seg[ 4 ]{ pt.x, pt.y, ph.x, ph.y };
					const auto ma = static_cast<std::uint8_t>( 230.0f * mf );
					glow.polyline( { seg, 4 }, xdraw::color{ r, g, b, static_cast<std::uint8_t>( ma * 0.55f ) }, false, 3.4f );
					list.polyline( { seg, 4 }, xdraw::color{ 255, 255, 255, ma }, false, 1.3f );
					list.circle_filled( ph.x, ph.y, 2.0f, xdraw::color{ 255, 255, 255, ma } );
				}
			}
		}

		// NL-style 3D branching lightning bolts + double-flicker sky flash
		if ( wcfg.storm_flash.value )
		{
			struct bolt_segment {
				math::vector3 a, b;
				bool is_fork;
			};
			static std::vector<bolt_segment> bolt_segs{};
			static float bolt_start{ -10.0f };
			static float next_bolt{ 0.8f };
			static float thunder_at{ -1.0f };
			static float thunder_vol{ 0.6f };
			static std::uint32_t bolt_rng{ 0x51a7e123u };
			const auto brf = [&]() {
				bolt_rng = bolt_rng * 1664525u + 1013904223u;
				return static_cast<float>( bolt_rng >> 8 ) / static_cast<float>( 1u << 24 );
			};

			if ( thunder_at > 0.0f && sim_time >= thunder_at )
			{
				thunder_at = -1.0f;
				( void )features::misc::impacts::play_sound(
					static_cast<int>( settings::misc::impacts::sound_type::custom ),
					thunder_vol, "thunder.wav" );
			}

			if ( sim_time >= next_bolt )
			{
				bolt_start = sim_time;
				next_bolt = sim_time + 3.5f + brf( ) * 5.0f;
				bolt_segs.clear( );

				const float ang = brf( ) * 2.0f * std::numbers::pi_v<float>;
				const float dist = 550.0f + brf( ) * 1300.0f;
				thunder_at = sim_time + std::clamp( dist / 1800.0f, 0.15f, 1.1f );
				thunder_vol = std::clamp( 0.85f - ( dist / 2600.0f ), 0.25f, 0.85f );
				const math::vector3 ground{
					cam_origin.x + std::cos( ang ) * dist,
					cam_origin.y + std::sin( ang ) * dist,
					cam_origin.z - 120.0f
				};
				constexpr int k_segs = 14;
				constexpr float k_height = 2400.0f;
				std::vector<math::vector3> trunk;
				trunk.reserve( k_segs + 1 );
				math::vector3 pt{ ground.x, ground.y, ground.z + k_height };
				trunk.push_back( pt );
				for ( int i = 1; i < k_segs; ++i )
				{
					const float wander = 125.0f * std::sin( static_cast<float>( i ) / k_segs * std::numbers::pi_v<float> );
					pt.x += ( brf( ) * 2.0f - 1.0f ) * wander;
					pt.y += ( brf( ) * 2.0f - 1.0f ) * wander;
					pt.z = ground.z + k_height * ( 1.0f - static_cast<float>( i ) / k_segs );
					trunk.push_back( pt );
				}
				trunk.push_back( ground );
				for ( std::size_t i = 1; i < trunk.size( ); ++i )
				{
					bolt_segs.push_back( { trunk[ i - 1 ], trunk[ i ], false } );
				}

				const int forks = 2 + static_cast<int>( brf( ) * 3.0f );
				for ( int f = 0; f < forks; ++f )
				{
					const std::size_t start_idx = 2 + static_cast<std::size_t>( brf( ) * ( k_segs - 5 ) );
					math::vector3 cur = trunk[ std::min( start_idx, trunk.size( ) - 2 ) ];
					const float fang = brf( ) * 2.0f * std::numbers::pi_v<float>;
					const int fsegs = 4 + static_cast<int>( brf( ) * 4.0f );
					for ( int s = 0; s < fsegs; ++s )
					{
						math::vector3 nxt{
							cur.x + std::cos( fang ) * ( 55.0f + brf( ) * 85.0f ) + ( brf( ) * 2.0f - 1.0f ) * 45.0f,
							cur.y + std::sin( fang ) * ( 55.0f + brf( ) * 85.0f ) + ( brf( ) * 2.0f - 1.0f ) * 45.0f,
							cur.z - ( 95.0f + brf( ) * 110.0f )
						};
						bolt_segs.push_back( { cur, nxt, true } );
						cur = nxt;
					}
				}
			}

			const float age = sim_time - bolt_start;
			if ( age >= 0.0f && age < 0.9f && !bolt_segs.empty( ) )
			{
				const float first = std::exp( -std::pow( ( age - 0.03f ) * 22.0f, 2.0f ) );
				const float second = 0.8f * std::exp( -std::pow( ( age - 0.16f ) * 18.0f, 2.0f ) );
				const float afterglow = 0.35f * std::exp( -age * 4.0f );
				const float level = std::clamp( first + second + afterglow, 0.0f, 1.0f );

				if ( level > 0.02f )
				{
					// Subtle double-flicker sky flash
					list.rect_filled( 0.0f, 0.0f, sw, sh,
						xdraw::color{ r, g, b, static_cast<std::uint8_t>( 26.0f * level ) } );

					for ( const auto& seg : bolt_segs )
					{
						const auto p0 = velocity::game::visual_camera.project( seg.a );
						const auto p1 = velocity::game::visual_camera.project( seg.b );
						if ( !velocity::game::camera_frame::projection_valid( p0 ) ||
							 !velocity::game::camera_frame::projection_valid( p1 ) ) continue;
						const float pts[ 4 ]{ p0.x, p0.y, p1.x, p1.y };
						const float w_scale = seg.is_fork ? 0.55f : 1.0f;
						const auto a_core = static_cast<std::uint8_t>( 255.0f * level * ( seg.is_fork ? 0.8f : 1.0f ) );
						const auto a_glow = static_cast<std::uint8_t>( 140.0f * level * w_scale );
						glow.polyline( { pts, 4 }, xdraw::color{ r, g, b, a_glow }, false, 11.0f * w_scale );
						list.polyline( { pts, 4 }, xdraw::color{ r, g, b, a_core }, false, 3.6f * w_scale );
						list.polyline( { pts, 4 }, xdraw::color{ 255, 255, 255, a_core }, false, 1.5f * w_scale );
					}
				}
			}
		}
	}
} // namespace features::world
