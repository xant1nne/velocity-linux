#include <core/features/movement/movement_feedback.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/settings.hpp>
#include <external/xdraw/xdraw.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>

namespace features::movement::feedback {
	namespace {
		std::mutex g_ps_mutex;
		ps_visual_snapshot g_ps_state{ };

		std::mutex g_chat_mutex;
		std::deque<std::string> g_chat_queue;

		struct effect_banner {
			std::string title;
			std::string sub;
			std::chrono::steady_clock::time_point started{ };
			float duration{ 0.45f };
			xdraw::color color{ 225, 240, 255, 115 };
		};
		std::mutex g_fx_mutex;
		effect_banner g_active_fx{ };
		std::atomic<bool> g_fx_alive{ false };
		std::atomic<bool> g_ps_alive{ false };

		struct detector_state {
			int last_cmd{ -1 };
			bool prev_on_ground{ true };
			float prev_vz{ 0.f };
			int eb_candidate_cmd{ 0 };
			float eb_from_vz{ 0.f };
			float eb_to_vz{ 0.f };
			float eb_speed{ 0.f };
			bool eb_predicted{ false };
			std::chrono::steady_clock::time_point last_eb_hit{ };
			int ps_ticks{ 0 };
			bool ps_announced{ false };
			std::chrono::steady_clock::time_point last_ps_hit{ };
			bool jb_pending{ false };
			std::chrono::steady_clock::time_point last_jb_hit{ };
			int ground_ticks{ 0 };
			int bhop_streak{ 0 };
			bool bhop_pending{ false };
			std::chrono::steady_clock::time_point last_bhop_hit{ };
			std::chrono::steady_clock::time_point last_wall_hit{ };
		};
		detector_state g_det{ };

		bool kind_enabled( tech_kind kind ) noexcept
		{
			const auto& fb = settings::g_movement.m_feedback;
			switch ( kind )
			{
			case tech_kind::edgebug: return fb.track_edgebug.value;
			case tech_kind::pixelsurf: return fb.track_pixelsurf.value;
			case tech_kind::bhop:
			case tech_kind::jumpbug: return fb.track_bhop.value;
			case tech_kind::texturebug:
			case tech_kind::risebug:
			case tech_kind::headsurf: return fb.track_wall_tech.value;
			}
			return false;
		}

		const char* kind_label( tech_kind kind ) noexcept
		{
			switch ( kind )
			{
			case tech_kind::edgebug: return "EDGEBUG";
			case tech_kind::pixelsurf: return "PIXELSURF";
			case tech_kind::bhop: return "BHOP";
			case tech_kind::jumpbug: return "JUMPBUG";
			case tech_kind::texturebug: return "TEXTUREBUG";
			case tech_kind::risebug: return "RISEBUG";
			case tech_kind::headsurf: return "HEADSURF";
			}
			return "MOVE";
		}

		const char* kind_hex_color( tech_kind kind ) noexcept
		{
			switch ( kind )
			{
			case tech_kind::edgebug: return "#7BE0FF";
			case tech_kind::pixelsurf: return "#FFFFFF";
			case tech_kind::bhop: return "#9EFFA8";
			case tech_kind::jumpbug: return "#FFD479";
			case tech_kind::texturebug: return "#C6A4FF";
			case tech_kind::risebug: return "#FF9EE0";
			case tech_kind::headsurf: return "#8CF5FF";
			}
			return "#FFFFFF";
		}

		void emit_feedback( tech_kind kind, float speed_2d, float detail_a, float detail_b, int count )
		{
			if ( !kind_enabled( kind ) ) return;
			const auto& fb = settings::g_movement.m_feedback;
			const auto now = std::chrono::steady_clock::now( );

			if ( fb.chat_log.value )
			{
				char buf[ 320 ]{ };
				const char* hex = kind_hex_color( kind );
				if ( kind == tech_kind::edgebug )
				{
					std::snprintf( buf, sizeof( buf ),
						"<font color='#7AA2F7'>[velocity]</font> <font color='#CCCCCC'>- </font>"
						"<font color='%s'>hit edgebug</font> <font color='#B8C0D0'>(vz %.0f -> %.1f, %.0f u/s)</font>",
						hex, detail_a, detail_b, speed_2d );
				}
				else if ( kind == tech_kind::bhop )
				{
					std::snprintf( buf, sizeof( buf ),
						"<font color='#7AA2F7'>[velocity]</font> <font color='#CCCCCC'>- </font>"
						"<font color='%s'>bhop x%d</font> <font color='#B8C0D0'>(%.0f u/s)</font>",
						hex, std::max( count, 1 ), speed_2d );
				}
				else if ( kind == tech_kind::pixelsurf )
				{
					std::snprintf( buf, sizeof( buf ),
						"<font color='#7AA2F7'>[velocity]</font> <font color='#CCCCCC'>- </font>"
						"<font color='%s'>hit pixelsurf</font> <font color='#B8C0D0'>(%.0f u/s)</font>",
						hex, speed_2d );
				}
				else if ( kind == tech_kind::jumpbug )
				{
					std::snprintf( buf, sizeof( buf ),
						"<font color='#7AA2F7'>[velocity]</font> <font color='#CCCCCC'>- </font>"
						"<font color='%s'>hit jumpbug</font> <font color='#B8C0D0'>(%.0f u/s)</font>",
						hex, speed_2d );
				}
				else
				{
					std::snprintf( buf, sizeof( buf ),
						"<font color='#7AA2F7'>[velocity]</font> <font color='#CCCCCC'>- </font>"
						"<font color='%s'>hit %s</font> <font color='#B8C0D0'>(%.0f u/s)</font>",
						hex, kind_label( kind ), speed_2d );
				}
				std::lock_guard lock( g_chat_mutex );
				if ( g_chat_queue.size( ) < 16 ) g_chat_queue.emplace_back( buf );
			}

			if ( fb.sound.value )
			{
				( void )features::misc::impacts::play_sound(
					fb.sound_type.value, std::clamp( fb.sound_volume.value, 0.05f, 1.0f ), { } );
			}

			if ( fb.screen_effect.value )
			{
				char sub[ 64 ]{ };
				if ( kind == tech_kind::bhop )
					std::snprintf( sub, sizeof( sub ), "x%d  •  %.0f u/s", std::max( count, 1 ), speed_2d );
				else
					std::snprintf( sub, sizeof( sub ), "%.0f u/s", speed_2d );
				std::lock_guard lock( g_fx_mutex );
				g_active_fx.title = kind_label( kind );
				g_active_fx.sub = sub;
				g_active_fx.started = now;
				g_active_fx.duration = std::clamp( fb.effect_duration.value, 0.15f, 1.5f );
				g_active_fx.color = fb.effect_color.value;
				g_fx_alive.store( true, std::memory_order_release );
			}
		}
	} // namespace

	void publish_ps_ledge( const math::vector3& a, const math::vector3& b, bool surfing, const math::vector3& feet )
	{
		const auto now = std::chrono::steady_clock::now( );
		std::lock_guard lock( g_ps_mutex );
		g_ps_state.has_ledge = true;
		g_ps_state.ledge_a = a;
		g_ps_state.ledge_b = b;
		g_ps_state.updated_at = now;

		if ( surfing )
		{
			if ( !g_ps_state.surfing )
			{
				g_ps_state.surf_trail.clear( );
			}
			const math::vector3 pt{ feet.x, feet.y, feet.z + 0.5f };
			if ( g_ps_state.surf_trail.empty( ) || ( pt - g_ps_state.surf_trail.back( ) ).length_sqr( ) >= 4.f )
			{
				g_ps_state.surf_trail.push_back( pt );
				if ( g_ps_state.surf_trail.size( ) > 256 )
					g_ps_state.surf_trail.erase( g_ps_state.surf_trail.begin( ) );
			}
			g_ps_state.trail_until = now + std::chrono::milliseconds( 3500 );
		}
		g_ps_state.surfing = surfing;
		g_ps_alive.store( true, std::memory_order_release );
	}

	void clear_ps_ledge( )
	{
		std::lock_guard lock( g_ps_mutex );
		g_ps_state.has_ledge = false;
		g_ps_state.surfing = false;
	}

	void observe_tick( int command_number, bool on_ground, const math::vector3& origin,
		const math::vector3& velocity, float gravity, bool eb_predicted, bool ps_surfing,
		bool jb_fired, bool bhop_fired )
	{
		const auto now = std::chrono::steady_clock::now( );
		const float speed_2d = std::hypot( velocity.x, velocity.y );
		const float lower = -8.293f * ( ( gravity > 0.f ? gravity : 800.f ) / 800.f );

		if ( g_det.last_cmd >= 0 && command_number != g_det.last_cmd + 1 )
		{
			g_det.eb_candidate_cmd = 0;
			g_det.ps_ticks = 0;
			g_det.ps_announced = false;
			g_det.jb_pending = false;
			g_det.bhop_pending = false;
		}
		g_det.last_cmd = command_number;

		// 1. Edgebug detection (exact 2-tick airborne stop -> fall on next tick).
		if ( g_det.eb_candidate_cmd && g_det.eb_candidate_cmd + 1 == command_number )
		{
			const bool fell_on = !on_ground && velocity.z < g_det.eb_to_vz - 1.f && !ps_surfing;
			if ( fell_on && now - g_det.last_eb_hit >= std::chrono::milliseconds( 500 ) )
			{
				g_det.last_eb_hit = now;
				emit_feedback( tech_kind::edgebug, g_det.eb_speed, g_det.eb_from_vz, g_det.eb_to_vz, 1 );
			}
			g_det.eb_candidate_cmd = 0;
		}
		else if ( g_det.eb_candidate_cmd && g_det.eb_candidate_cmd + 1 < command_number )
		{
			g_det.eb_candidate_cmd = 0;
		}

		const bool fall_stopped = !g_det.prev_on_ground && !on_ground &&
			g_det.prev_vz <= -100.f && velocity.z >= lower - 1.f && velocity.z <= 2.f && speed_2d > 10.f;
		if ( fall_stopped )
		{
			g_det.eb_candidate_cmd = command_number;
			g_det.eb_from_vz = g_det.prev_vz;
			g_det.eb_to_vz = velocity.z;
			g_det.eb_speed = speed_2d;
			g_det.eb_predicted = eb_predicted;
		}

		// 2. PixelSurf detection (2+ consecutive ticks surfing on ledge).
		if ( ps_surfing && !on_ground )
		{
			++g_det.ps_ticks;
			if ( g_det.ps_ticks >= 2 && !g_det.ps_announced &&
				 now - g_det.last_ps_hit >= std::chrono::milliseconds( 800 ) )
			{
				g_det.ps_announced = true;
				g_det.last_ps_hit = now;
				emit_feedback( tech_kind::pixelsurf, speed_2d, origin.z, 0.f, 1 );
			}
		}
		else
		{
			g_det.ps_ticks = 0;
			g_det.ps_announced = false;
		}

		// 3. Jumpbug detection.
		if ( jb_fired ) g_det.jb_pending = true;
		if ( g_det.jb_pending && !on_ground && velocity.z > 180.f )
		{
			g_det.jb_pending = false;
			if ( now - g_det.last_jb_hit >= std::chrono::milliseconds( 450 ) )
			{
				g_det.last_jb_hit = now;
				emit_feedback( tech_kind::jumpbug, speed_2d, velocity.z, 0.f, 1 );
			}
		}
		else if ( on_ground )
		{
			g_det.jb_pending = false;
		}

		// 4. Bhop streak detection.
		if ( on_ground )
		{
			++g_det.ground_ticks;
			if ( g_det.ground_ticks > 3 ) g_det.bhop_streak = 0;
		}
		else
		{
			g_det.ground_ticks = 0;
		}
		if ( bhop_fired ) g_det.bhop_pending = true;
		if ( g_det.bhop_pending && !on_ground && velocity.z > 180.f && g_det.prev_on_ground )
		{
			g_det.bhop_pending = false;
			++g_det.bhop_streak;
			if ( g_det.bhop_streak >= 2 && speed_2d >= 260.f &&
				 now - g_det.last_bhop_hit >= std::chrono::milliseconds( 350 ) )
			{
				g_det.last_bhop_hit = now;
				emit_feedback( tech_kind::bhop, speed_2d, 0.f, 0.f, g_det.bhop_streak );
			}
		}

		g_det.prev_on_ground = on_ground;
		g_det.prev_vz = velocity.z;
	}

	void report_hit( tech_kind kind, float speed_2d, float detail_a, float detail_b, int count )
	{
		const auto now = std::chrono::steady_clock::now( );
		if ( now - g_det.last_wall_hit < std::chrono::milliseconds( 700 ) ) return;
		g_det.last_wall_hit = now;
		emit_feedback( kind, speed_2d, detail_a, detail_b, count );
	}

	void poll_main_thread( )
	{
		std::string msg;
		{
			std::lock_guard lock( g_chat_mutex );
			if ( g_chat_queue.empty( ) ) return;
			msg = std::move( g_chat_queue.front( ) );
			g_chat_queue.pop_front( );
		}
		( void )features::misc::impacts::print_chat_html( msg );
	}

	bool has_active_visuals( ) noexcept
	{
		return g_fx_alive.load( std::memory_order_acquire ) || g_ps_alive.load( std::memory_order_acquire );
	}

	ps_visual_snapshot snapshot_ps_visuals( )
	{
		const auto now = std::chrono::steady_clock::now( );
		std::lock_guard lock( g_ps_mutex );
		if ( g_ps_state.has_ledge && now - g_ps_state.updated_at > std::chrono::milliseconds( 250 ) )
		{
			g_ps_state.has_ledge = false;
			g_ps_state.surfing = false;
		}
		if ( !g_ps_state.surf_trail.empty( ) && now > g_ps_state.trail_until )
		{
			g_ps_state.surf_trail.clear( );
		}
		if ( !g_ps_state.has_ledge && g_ps_state.surf_trail.empty( ) )
		{
			g_ps_alive.store( false, std::memory_order_release );
		}
		return g_ps_state;
	}

	void draw_screen_effects( )
	{
		if ( !g_fx_alive.load( std::memory_order_acquire ) ) return;
		effect_banner fx{ };
		{
			std::lock_guard lock( g_fx_mutex );
			fx = g_active_fx;
		}
		const auto now = std::chrono::steady_clock::now( );
		const float elapsed = std::chrono::duration<float>( now - fx.started ).count( );
		const float banner_dur = std::max( fx.duration, 0.9f );
		if ( elapsed < 0.f || elapsed >= banner_dur )
		{
			g_fx_alive.store( false, std::memory_order_release );
			return;
		}

		const auto [ vpw, vph ] = xdraw::viewport_size( );
		const float vp_w = static_cast<float>( vpw );
		const float vp_h = static_cast<float>( vph );
		if ( vp_w <= 1.f || vp_h <= 1.f ) return;
		auto& list = xdraw::get( xdraw::layer::top );

		// 1. Quadratic-fade screen-edge glow flash (Solace-inspired, edge vignette so crosshair stays clear).
		if ( elapsed < fx.duration )
		{
			const float rem = 1.f - std::clamp( elapsed / fx.duration, 0.f, 1.f );
			const float alpha = float( fx.color.a ) * rem * rem;
			if ( alpha > 1.f )
			{
				const auto c_edge = xdraw::color( fx.color.r, fx.color.g, fx.color.b, static_cast<std::uint8_t>( std::clamp( alpha, 0.f, 255.f ) ) );
				const auto c_zero = xdraw::color( fx.color.r, fx.color.g, fx.color.b, 0 );
				const float band = std::min( vp_w, vp_h ) * 0.14f;
				list.rect_filled_gradient( 0.f, 0.f, vp_w, band, c_edge, c_edge, c_zero, c_zero );
				list.rect_filled_gradient( 0.f, vp_h - band, vp_w, band, c_zero, c_zero, c_edge, c_edge );
				list.rect_filled_gradient( 0.f, 0.f, band, vp_h, c_edge, c_zero, c_zero, c_edge );
				list.rect_filled_gradient( vp_w - band, 0.f, band, vp_h, c_zero, c_edge, c_edge, c_zero );
			}
		}

		// 2. Clean floating pill notification below crosshair.
		const float fade_in = std::clamp( elapsed / 0.08f, 0.f, 1.f );
		const float fade_out = std::clamp( ( banner_dur - elapsed ) / 0.25f, 0.f, 1.f );
		const float a = fade_in * fade_out;
		if ( a > 0.02f )
		{
			const std::string line = fx.title + "  " + fx.sub;
			auto* font = xdraw::primary_font( );
			const auto [ tw, th ] = font ? xdraw::measure_text( line, font ) : std::pair<float, float>{ 120.f, 16.f };
			const float pw = tw + 22.f;
			const float ph = th + 10.f;
			const float cx = vp_w * 0.5f;
			const float cy = vp_h * 0.72f - ( 1.f - fade_in ) * 8.f;
			const float rx = cx - pw * 0.5f;
			const float ry = cy - ph * 0.5f;
			const xdraw::corner_radius rad{ 5.f };
			list.rect_filled( rx, ry, pw, ph, xdraw::color( 12, 14, 20, static_cast<std::uint8_t>( 185.f * a ) ), rad );
			list.rect( rx, ry, pw, ph, xdraw::color( fx.color.r, fx.color.g, fx.color.b, static_cast<std::uint8_t>( 200.f * a ) ), rad, 1.f );
			if ( font )
			{
				list.text( cx - tw * 0.5f, cy - th * 0.5f, line,
					xdraw::color( 255, 255, 255, static_cast<std::uint8_t>( 245.f * a ) ), font );
			}
		}
	}
} // namespace features::movement::feedback
