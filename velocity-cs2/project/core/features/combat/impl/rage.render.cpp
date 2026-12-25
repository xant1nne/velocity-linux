
// ================================================================================
// t.me/imguisource_bot | t.me/ImGui_Source_FIXNEY (ImGui Source) | t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/combat/combat.hpp>
#include <core/features/combat/quickpeek_state.hpp>
#include <numbers>
#include <core/features/esp/visuals.hpp>
#include <core/settings.hpp>
#include <external/xdraw/xdraw.hpp>

#include <cmath>

namespace features::combat {
	using velocity::game::combat_offset;

	void rage::on_render( xdraw::draw_list& draw_list )
	{
		this->draw_penetration_crosshair( draw_list );
		if (settings::g_combat.m_quickpeek.enabled.value) if (const auto state=quickpeek_state::current()) {
			const auto color=state->returning ? settings::g_combat.m_quickpeek.retrack_color.value : settings::g_combat.m_quickpeek.color.value;
			constexpr int segments=48;
			constexpr float radius=20.f;
			const float pulse_t = std::fmod( static_cast<float>(
				std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( ) ) * 1.15f, 1.0f );
			const float pulse_r = radius * ( 0.25f + 0.75f * pulse_t );
			const auto pulse_a = static_cast<std::uint8_t>( static_cast<float>( color.a ) * ( 1.0f - pulse_t ) * 0.75f );

			float poly[ segments * 2 ]{ };
			int valid_pts = 0;
			auto& glow = xdraw::get_glow( );
			for ( int i = 0; i < segments; ++i )
			{
				const float a = float( i ) * 2.f * std::numbers::pi_v<float> / segments;
				const float b = float( i + 1 ) * 2.f * std::numbers::pi_v<float> / segments;
				const auto p0 = velocity::game::visual_camera.project( state->anchor + math::vector3{ std::cos( a ) * radius, std::sin( a ) * radius, 1.f } );
				const auto p1 = velocity::game::visual_camera.project( state->anchor + math::vector3{ std::cos( b ) * radius, std::sin( b ) * radius, 1.f } );
				if ( velocity::game::camera_frame::projection_valid( p0 ) )
				{
					poly[ valid_pts * 2 ] = p0.x;
					poly[ valid_pts * 2 + 1 ] = p0.y;
					++valid_pts;
				}
				if ( velocity::game::camera_frame::projection_valid( p0 ) && velocity::game::camera_frame::projection_valid( p1 ) )
				{
					glow.line( p0.x, p0.y, p1.x, p1.y, color.alpha( static_cast<std::uint8_t>( color.a * 0.65f ) ), 4.5f );
					draw_list.line( p0.x, p0.y, p1.x, p1.y, color, 1.85f );
				}
				// Inner pulsing radar ring
				const auto q0 = velocity::game::visual_camera.project( state->anchor + math::vector3{ std::cos( a ) * pulse_r, std::sin( a ) * pulse_r, 1.2f } );
				const auto q1 = velocity::game::visual_camera.project( state->anchor + math::vector3{ std::cos( b ) * pulse_r, std::sin( b ) * pulse_r, 1.2f } );
				if ( pulse_a > 6 && velocity::game::camera_frame::projection_valid( q0 ) && velocity::game::camera_frame::projection_valid( q1 ) )
				{
					draw_list.line( q0.x, q0.y, q1.x, q1.y, color.alpha( pulse_a ), 1.2f );
				}
			}
			if ( valid_pts >= 3 )
			{
				draw_list.convex_filled( { poly, static_cast<std::size_t>( valid_pts * 2 ) },
										 color.alpha( static_cast<std::uint8_t>( color.a * 0.16f ) ) );
			}
			// Center dot + subtle vertical beacon when returning
			const auto c_bot = velocity::game::visual_camera.project( state->anchor + math::vector3{ 0.f, 0.f, 1.5f } );
			if ( velocity::game::camera_frame::projection_valid( c_bot ) )
			{
				glow.circle_filled( c_bot.x, c_bot.y, 4.0f, color.alpha( static_cast<std::uint8_t>( color.a * 0.7f ) ) );
				draw_list.circle_filled( c_bot.x, c_bot.y, 2.0f, xdraw::color{ 255, 255, 255, color.a } );
				if ( state->returning )
				{
					const auto c_top = velocity::game::visual_camera.project( state->anchor + math::vector3{ 0.f, 0.f, 22.f } );
					if ( velocity::game::camera_frame::projection_valid( c_top ) )
					{
						const float bpts[ 4 ]{ c_bot.x, c_bot.y, c_top.x, c_top.y };
						const xdraw::color bcols[ 2 ]{ color, color.alpha( 0 ) };
						glow.polyline_gradient( bpts, bcols, false, 3.5f );
						draw_list.polyline_gradient( bpts, bcols, false, 1.5f );
					}
				}
			}
		}

		if ( !settings::g_combat.m_ragebot.enabled.value ) return;
		std::vector<debug_point> points;
		{
			std::unique_lock lock( m_debug_mtx, std::try_to_lock );
			if ( !lock.owns_lock( ) ) return;
			points = m_published_debug_points;
		}

		for ( const auto& pt : points )
		{
			const auto screen = velocity::game::visual_camera.project( pt.position );
			if ( !velocity::game::camera_frame::projection_valid( screen ) )
			{
				continue;
			}

			xdraw::color col{ };
			switch ( pt.hitbox_index )
			{
			case 0:
				col = { 255, 80, 80 }; break;
			case 2: case 3:
				col = { 220, 220, 60 }; break;
			case 4: case 5: case 6:
				col = { 255, 160, 60 }; break;
			case 7: case 8: case 9: case 10: case 11: case 12:
				col = { 80, 160, 255 }; break;
			case 13: case 14: case 15: case 16: case 17: case 18:
				col = { 180, 80, 255 }; break;
			default:
				col = { 200, 200, 200 }; break;
			}

			const auto alpha = pt.is_center ? std::uint8_t{ 255 } : std::uint8_t{ 160 };
			const auto radius = pt.is_center ? 3.5f : 2.0f;

			draw_list.circle_filled( screen.x, screen.y, radius, col.alpha( alpha ) );
		}
	}

	void rage::draw_penetration_crosshair( xdraw::draw_list& draw_list ) const
	{
		const auto& cfg = settings::g_combat.m_penetration_crosshair;
		if ( !cfg.enabled.value )
		{
			return;
		}

		const auto state = this->m_penetration_crosshair_state.load( std::memory_order_relaxed );
		const auto local = velocity::game::latest_local_player( );
		if ( state == penetration_crosshair_state::unavailable || !local || !local->alive( ) || local->in_cinematic )
		{
			return;
		}

		const auto can_pen = ( state == penetration_crosshair_state::penetrable );
		// Soft pastel blend over configured colors (memesense-style soft mint / soft coral)
		const auto raw_fill = ( can_pen ? cfg.can_penetrate_fill.value : cfg.blocked_fill.value );
		const auto raw_outline = ( can_pen ? cfg.can_penetrate_outline.value : cfg.blocked_outline.value );
		const auto soften = []( xdraw::color c, std::uint8_t a_cap ) -> xdraw::color {
			return xdraw::color{
				static_cast<std::uint8_t>( std::min<int>( 255, static_cast<int>( c.r * 0.78f + 42.0f ) ) ),
				static_cast<std::uint8_t>( std::min<int>( 255, static_cast<int>( c.g * 0.78f + 42.0f ) ) ),
				static_cast<std::uint8_t>( std::min<int>( 255, static_cast<int>( c.b * 0.78f + 42.0f ) ) ),
				std::min( c.a, a_cap )
			};
		};
		const auto fill = soften( raw_fill, 155 );
		const auto outline = soften( raw_outline, 210 );

		// Memesense-style 3D wall-aligned penetration quad, zero-lag via live camera ray-plane intersection
		if ( this->m_pen_has_surface.load( std::memory_order_acquire ) && velocity::game::visual_camera.valid )
		{
			const math::vector3 normal{
				this->m_pen_nx.load( std::memory_order_relaxed ),
				this->m_pen_ny.load( std::memory_order_relaxed ),
				this->m_pen_nz.load( std::memory_order_relaxed )
			};
			const float plane_d = this->m_pen_plane_d.load( std::memory_order_relaxed );
			const float fallback_dist = this->m_pen_dist.load( std::memory_order_relaxed );

			math::vector3 cam_fwd{ };
			math::helpers::angle_vectors_left( velocity::game::visual_camera.angles, &cam_fwd );
			const auto& cam_org = velocity::game::visual_camera.origin;
			const float denom = cam_fwd.dot( normal );
			float t = fallback_dist;
			if ( std::abs( denom ) > 0.08f )
			{
				const float hit_t = ( plane_d - cam_org.dot( normal ) ) / denom;
				if ( hit_t > 8.0f && hit_t < 4096.0f && std::abs( hit_t - fallback_dist ) < 400.0f )
				{
					t = hit_t;
				}
			}
			const auto center = cam_org + cam_fwd * t + normal * 0.35f;
			constexpr float sz = 4.5f;

			// True orthonormal tangent/bitangent basis from surface normal (fits any angled wall, ramp, or floor)
			const math::vector3 ref_up = std::abs( normal.z ) < 0.9f ? math::vector3{ 0.0f, 0.0f, 1.0f } : math::vector3{ 1.0f, 0.0f, 0.0f };
			const auto right = math::vector3{
				ref_up.y * normal.z - ref_up.z * normal.y,
				ref_up.z * normal.x - ref_up.x * normal.z,
				ref_up.x * normal.y - ref_up.y * normal.x
			}.normalized( );
			const auto up = math::vector3{
				normal.y * right.z - normal.z * right.y,
				normal.z * right.x - normal.x * right.z,
				normal.x * right.y - normal.y * right.x
			}.normalized( );

			const auto tl = center - right * sz + up * sz;
			const auto tr = center + right * sz + up * sz;
			const auto br = center + right * sz - up * sz;
			const auto bl = center - right * sz - up * sz;

			const auto p0 = velocity::game::visual_camera.project( tl );
			const auto p1 = velocity::game::visual_camera.project( tr );
			const auto p2 = velocity::game::visual_camera.project( br );
			const auto p3 = velocity::game::visual_camera.project( bl );
			if ( velocity::game::camera_frame::projection_valid( p0 ) &&
				 velocity::game::camera_frame::projection_valid( p1 ) &&
				 velocity::game::camera_frame::projection_valid( p2 ) &&
				 velocity::game::camera_frame::projection_valid( p3 ) )
			{
				const float poly[ 8 ]{ p0.x, p0.y, p1.x, p1.y, p2.x, p2.y, p3.x, p3.y };
				if ( cfg.glow )
				{
					auto& glow = xdraw::get_glow( );
					const auto ga = static_cast<std::uint8_t>( std::clamp( static_cast<float>( fill.a ) * cfg.glow_strength.value * 0.85f, 0.0f, 255.0f ) );
					glow.convex_filled( { poly, 8 }, fill.alpha( ga ) );
					glow.polyline( { poly, 8 }, outline.alpha( ga ), true, 2.2f );
				}
				draw_list.convex_filled( { poly, 8 }, fill );
				draw_list.polyline( { poly, 8 }, outline, true, 1.15f );
				return;
			}
		}

		// Fallback 2D center quad if looking at skybox
		const auto [ screen_w, screen_h ] = xdraw::viewport_size( );
		const auto cx = std::floorf( static_cast<float>( screen_w ) * 0.5f );
		const auto cy = std::floorf( static_cast<float>( screen_h ) * 0.5f );
		constexpr auto half_size{ 3.0f };
		constexpr auto outline_size{ 1.0f };

		if ( cfg.glow )
		{
			auto& glow = xdraw::get_glow( );
			const auto glow_a = static_cast<std::uint8_t>( static_cast<float>( outline.a ) * cfg.glow_strength );
			const auto glow_col = outline.alpha( glow_a );

			glow.rect_filled(
				cx - half_size - outline_size, cy - half_size - outline_size,
				( half_size + outline_size ) * 2.0f, ( half_size + outline_size ) * 2.0f, glow_col
			);
		}

		draw_list.rect_filled(
			cx - half_size - outline_size, cy - half_size - outline_size,
			( half_size + outline_size ) * 2.0f, ( half_size + outline_size ) * 2.0f, outline
		);
		draw_list.rect_filled( cx - half_size, cy - half_size, half_size * 2.0f, half_size * 2.0f, fill );
	}

} // namespace features::combat
