#include <pch/platform.hpp>
#include <core/features/esp/projectile/inferno.overlay.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/systems/equipment_icons.hpp>
namespace velocity::game {
	namespace detail {

		static constexpr const char* k_fire_svg{
			R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 24 24"><path fill="#ffffff" d="M12 23a7.5 7.5 0 0 1-5.138-12.963C8.204 8.774 11.5 6.5 11 1.5c6 4 9 8 3 14c1 0 2.5 0 5-2.47c.27.773.5 1.604.5 2.47A7.5 7.5 0 0 1 12 23"/></svg>)"
		};

		struct fire_icon {
			std::shared_ptr<xdraw::texture> texture;
			int width{ }, height{ };
		};
		fire_icon fire;
		const fire_icon* get_fire_icon( )
		{
			if ( !fire.texture || !fire.texture->descriptor )
			{
				fire.texture = xdraw::load_svg( k_fire_svg, .75f, &fire.width, &fire.height );
			}
			return fire.texture ? &fire : nullptr;
		}

		constexpr auto edge_padding{ 52.0f };
		constexpr auto icon_radius{ 18.0f };
		constexpr auto arc_radius{ 22.0f };
		constexpr auto arc_thickness{ 2.75f };
		constexpr auto segments{ 32 };
		constexpr auto arrow_length{ 11.0f };
		constexpr auto arrow_spread{ 0.45f };
		constexpr auto arrow_arc_segments{ 10 };
		constexpr auto arrow_gap{ 3.5f };
		constexpr auto arrow_base_r{ arc_radius + arrow_gap };
		constexpr auto arrow_tip_r{ arrow_base_r + arrow_length };

		constexpr auto fade_speed{ 3.0f };
		constexpr auto anchor_world_offset_z{ 80.0f };

	} // namespace detail

	void inferno_overlay::add_indicator( xdraw::draw_list& draw_list, float cx, float cy, float dir_angle,
										 bool has_arrow, float timer_frac, float alpha, bool is_fire,
										 const settings::esp::projectile::overlay::indicator::group& cfg )
	{
		if ( alpha <= 0.0f )
		{
			return;
		}

		constexpr auto two_pi{ std::numbers::pi_v<float> * 2.0f };
		constexpr auto half_pi{ std::numbers::pi_v<float> * 0.5f };

		{
			const auto& bg = cfg.background_color.value;
			const auto ba = static_cast<std::uint8_t>( static_cast<float>( bg.a ) * alpha );
			draw_list.circle_filled( cx, cy, detail::icon_radius, xdraw::color{ bg.r, bg.g, bg.b, ba },
									 detail::segments );
		}

		const auto& icon_col = cfg.icon_color.value;
		const auto icon_a = static_cast<std::uint8_t>( static_cast<float>( icon_col.a ) * alpha );
		const auto icon_tint = xdraw::color{ icon_col.r, icon_col.g, icon_col.b, icon_a };

		if ( is_fire )
		{
			const auto ico = detail::get_fire_icon( );
			if ( ico && ico->texture )
			{
				const auto iw = static_cast<float>( ico->width );
				const auto ih = static_cast<float>( ico->height );
				draw_list.image( std::floorf( cx - iw * 0.5f ), std::floorf( cy - ih * 0.5f ), iw, ih,
								 ico->texture.get( ), icon_tint );
			}
		}
		else
		{
			const auto ico = equipment_icons.get( "hegrenade", 0.55f );
			if ( ico && ico->texture )
			{
				const auto iw = static_cast<float>( ico->width );
				const auto ih = static_cast<float>( ico->height );
				draw_list.image( std::floorf( cx - iw * 0.5f ), std::floorf( cy - ih * 0.5f ), iw, ih,
								 ico->texture.get( ), icon_tint );
			}
		}

		const auto arc_end = timer_frac * two_pi;

		if ( arc_end > 0.01f )
		{
			const auto& arc_col = cfg.arc_color.value;
			const auto aa = static_cast<std::uint8_t>( static_cast<float>( arc_col.a ) * alpha );
			const auto arc_tint = xdraw::color{ arc_col.r, arc_col.g, arc_col.b, aa };
			const auto arc_segs = std::max( 3, static_cast<int>( detail::segments * timer_frac ) );

			std::vector<float> arc_pts;
			arc_pts.reserve( ( static_cast<std::size_t>( arc_segs ) + 1 ) * 2 );

			for ( auto i = 0; i <= arc_segs; ++i )
			{
				const auto t = static_cast<float>( i ) / static_cast<float>( arc_segs );
				const auto a = -half_pi + t * arc_end;
				arc_pts.push_back( cx + std::cosf( a ) * detail::arc_radius );
				arc_pts.push_back( cy + std::sinf( a ) * detail::arc_radius );
			}

			const auto span = std::span<const float>( arc_pts.data( ), arc_pts.size( ) );
			draw_list.polyline( span, arc_tint, false, detail::arc_thickness );

			if ( cfg.glow.value )
			{
				auto& glow = xdraw::get_glow( );
				const auto ga =
					static_cast<std::uint8_t>( static_cast<float>( arc_col.a ) * cfg.glow_strength * alpha );
				glow.polyline( span, xdraw::color{ arc_col.r, arc_col.g, arc_col.b, ga }, false,
							   detail::arc_thickness + 2.0f );
			}
		}

		if ( has_arrow )
		{
			const auto tip_x = cx + std::cosf( dir_angle ) * detail::arrow_tip_r;
			const auto tip_y = cy + std::sinf( dir_angle ) * detail::arrow_tip_r;

			const auto base_left_angle = dir_angle - detail::arrow_spread;
			const auto base_right_angle = dir_angle + detail::arrow_spread;

			std::vector<float> arrow_pts;
			arrow_pts.reserve( ( detail::arrow_arc_segments + 3 ) * 2 );

			arrow_pts.push_back( tip_x );
			arrow_pts.push_back( tip_y );

			arrow_pts.push_back( cx + std::cosf( base_right_angle ) * detail::arrow_base_r );
			arrow_pts.push_back( cy + std::sinf( base_right_angle ) * detail::arrow_base_r );

			for ( auto i = detail::arrow_arc_segments - 1; i >= 1; --i )
			{
				const auto t = static_cast<float>( i ) / static_cast<float>( detail::arrow_arc_segments );
				const auto a = base_left_angle + t * ( base_right_angle - base_left_angle );
				arrow_pts.push_back( cx + std::cosf( a ) * detail::arrow_base_r );
				arrow_pts.push_back( cy + std::sinf( a ) * detail::arrow_base_r );
			}

			arrow_pts.push_back( cx + std::cosf( base_left_angle ) * detail::arrow_base_r );
			arrow_pts.push_back( cy + std::sinf( base_left_angle ) * detail::arrow_base_r );

			const auto arrow_span = std::span<const float>( arrow_pts.data( ), arrow_pts.size( ) );

			const auto& arc_col = cfg.arc_color.value;
			const auto aa = static_cast<std::uint8_t>( static_cast<float>( arc_col.a ) * alpha );
			draw_list.convex_filled( arrow_span, xdraw::color{ arc_col.r, arc_col.g, arc_col.b, aa } );

			if ( cfg.glow.value )
			{
				auto& glow = xdraw::get_glow( );
				const auto ga =
					static_cast<std::uint8_t>( static_cast<float>( arc_col.a ) * cfg.glow_strength * alpha );
				glow.convex_filled( arrow_span, xdraw::color{ arc_col.r, arc_col.g, arc_col.b, ga } );
			}
		}
	}

	void inferno_overlay::add_inferno( xdraw::draw_list& draw_list, xdraw::draw_list& middle_draw_list,
									   const inferno_frame& entity,
									   const settings::esp::projectile::overlay::infernos& cfg )
	{
		constexpr auto num_directions{ 15 };
		constexpr auto two_pi{ std::numbers::pi_v<float> * 2.0f };
		constexpr auto lerp_speed{ 6.0f };

		const auto delta_time = xdraw::delta_time( );
		const auto drawable_count = entity.count;
		auto& state = this->m_inferno_states[ entity.handle ];

		const auto count = std::min( std::max( drawable_count, 0 ), 64 );
		const auto lerp_t = std::fminf( lerp_speed * delta_time, 1.0f );

		std::vector<math::vector3> world_points;
		math::vector3 avg_pos{ };
		auto active_count{ 0 };
		auto any_active{ false };

		for ( auto i = 0; i < count; ++i )
		{
			if ( !entity.patches[ i ].burning )
			{
				continue;
			}

			const auto& patch = entity.patches[ i ];
			const auto position = patch.position;
			const auto current_radius = patch.radius;
			const auto target_radius = patch.target_radius;

			if ( current_radius < 1.0f )
			{
				continue;
			}

			any_active = true;
			avg_pos = avg_pos + position;
			++active_count;

			const auto extent = std::fmaxf( 60.0f, current_radius );

			for ( auto d = 0; d < num_directions; ++d )
			{
				const auto idx = i * num_directions + d;
				const auto angle = two_pi * static_cast<float>( d ) / static_cast<float>( num_directions );
				const auto dx = std::cosf( angle );
				const auto dy = std::sinf( angle );

				const auto trace_frac = patch.traces[ d ];
				const auto target = std::fminf( trace_frac * target_radius, extent );

				state.current_radii[ idx ] += ( target - state.current_radii[ idx ] ) * lerp_t;

				world_points.push_back( position + math::vector3{ dx * state.current_radii[ idx ],
																  dy * state.current_radii[ idx ], 0.0f } );
			}
		}

		if ( any_active )
		{
			state.fade_alpha = std::fminf( state.fade_alpha + detail::fade_speed * delta_time, 1.0f );
			state.was_active = true;
			state.last_world_points = world_points;

			if ( state.spawn_time == std::chrono::steady_clock::time_point{ } )
			{
				state.spawn_time = std::chrono::steady_clock::now( );
			}
		}
		else if ( state.was_active )
		{
			state.fade_alpha -= detail::fade_speed * delta_time;

			if ( state.fade_alpha <= 0.0f )
			{
				this->m_inferno_states.erase( entity.handle );
				return;
			}

			world_points = state.last_world_points;
		}
		else
		{
			this->m_inferno_states.erase( entity.handle );
			return;
		}

		if ( active_count > 0 )
		{
			state.last_avg_pos = avg_pos * ( 1.0f / static_cast<float>( active_count ) );
		}

		if ( cfg.area_3d.value && world_points.size( ) >= 3 )
		{
			// Build true 3D world-space XY convex hull (preserving each vertex's world Z)
			auto sorted_wp = world_points;
			std::ranges::sort( sorted_wp, []( const math::vector3& a, const math::vector3& b ) {
				return a.x < b.x || ( a.x == b.x && a.y < b.y );
			} );

			std::vector<math::vector3> hull_lower;
			std::vector<math::vector3> hull_upper;
			hull_lower.reserve( sorted_wp.size( ) );
			hull_upper.reserve( sorted_wp.size( ) );

			const auto cross_xy = []( const math::vector3& o, const math::vector3& a, const math::vector3& b ) {
				return ( a.x - o.x ) * ( b.y - o.y ) - ( a.y - o.y ) * ( b.x - o.x );
			};

			for ( const auto& p : sorted_wp )
			{
				while ( hull_lower.size( ) >= 2 &&
						cross_xy( hull_lower[ hull_lower.size( ) - 2 ], hull_lower.back( ), p ) <= 0.0f )
				{
					hull_lower.pop_back( );
				}
				hull_lower.push_back( p );
			}
			for ( auto it = sorted_wp.rbegin( ); it != sorted_wp.rend( ); ++it )
			{
				while ( hull_upper.size( ) >= 2 &&
						cross_xy( hull_upper[ hull_upper.size( ) - 2 ], hull_upper.back( ), *it ) <= 0.0f )
				{
					hull_upper.pop_back( );
				}
				hull_upper.push_back( *it );
			}
			if ( !hull_lower.empty( ) ) hull_lower.pop_back( );
			if ( !hull_upper.empty( ) ) hull_upper.pop_back( );
			hull_lower.insert( hull_lower.end( ), hull_upper.begin( ), hull_upper.end( ) );

			if ( hull_lower.size( ) >= 3 )
			{
				// Subdivide long 3D perimeter edges so perspective walls & curved wave rims stay smooth
				std::vector<math::vector3> ring;
				ring.reserve( hull_lower.size( ) * 2 );
				for ( std::size_t i = 0; i < hull_lower.size( ); ++i )
				{
					const auto& a = hull_lower[ i ];
					const auto& b = hull_lower[ ( i + 1 ) % hull_lower.size( ) ];
					ring.push_back( a );
					const float edge_len = std::hypot( b.x - a.x, b.y - a.y );
					const int splits = std::clamp( static_cast<int>( edge_len / 28.0f ), 0, 4 );
					for ( int s = 1; s <= splits; ++s )
					{
						const float t = static_cast<float>( s ) / static_cast<float>( splits + 1 );
						ring.push_back( math::vector3{
							a.x + ( b.x - a.x ) * t,
							a.y + ( b.y - a.y ) * t,
							a.z + ( b.z - a.z ) * t } );
					}
				}

				const auto alpha_scale = state.fade_alpha;
				const auto& fill_col = cfg.fill_color.value;
				const auto& out_col = cfg.outline_color.value;
				const float wall_h = std::clamp( cfg.area_3d_height.value, 16.0f, 96.0f );
				const float anim_t =
					std::chrono::duration<float>( std::chrono::steady_clock::now( ) - state.spawn_time ).count( );
				const float fire_frac =
					entity.lifetime > 0.01f ? std::clamp( 1.0f - anim_t / entity.lifetime, 0.0f, 1.0f ) : 1.0f;

				math::vector3 center_3d{ };
				for ( const auto& p : ring ) center_3d = center_3d + p;
				center_3d = center_3d * ( 1.0f / static_cast<float>( ring.size( ) ) );

				const std::size_t n = ring.size( );
				std::vector<math::vector2> bot_2d( n );
				std::vector<math::vector2> top_2d( n );
				std::vector<bool> bot_ok( n, false );
				std::vector<bool> top_ok( n, false );
				std::vector<float> floor_poly;
				floor_poly.reserve( n * 2 );

				for ( std::size_t i = 0; i < n; ++i )
				{
					const float phase = static_cast<float>( i ) * 0.75f;
					const float wave = 0.80f + 0.20f * std::sinf( anim_t * 3.8f + phase );
					const float h = wall_h * wave * ( 0.45f + 0.55f * std::sqrtf( std::max( fire_frac, 0.05f ) ) );
					const math::vector3 bp{ ring[ i ].x, ring[ i ].y, ring[ i ].z + 1.5f };
					const math::vector3 tp{ ring[ i ].x, ring[ i ].y, ring[ i ].z + 1.5f + h };

					const auto pb = visual_camera.project( bp );
					const auto pt = visual_camera.project( tp );
					if ( visual_camera.projection_valid( pb ) )
					{
						bot_2d[ i ] = pb;
						bot_ok[ i ] = true;
						floor_poly.push_back( pb.x );
						floor_poly.push_back( pb.y );
					}
					if ( visual_camera.projection_valid( pt ) )
					{
						top_2d[ i ] = pt;
						top_ok[ i ] = true;
					}
				}

				// Layer 1: 3D ground glowing pool + perspective-accurate concentric heat rings
				if ( floor_poly.size( ) >= 6 )
				{
					const auto base_fa = static_cast<std::uint8_t>(
						std::clamp( static_cast<float>( fill_col.a ) * 1.15f * alpha_scale, 0.0f, 255.0f ) );
					draw_list.convex_filled( floor_poly, xdraw::color{ fill_col.r, fill_col.g, fill_col.b, base_fa } );

					constexpr int inner_rings = 3;
					for ( int r = 1; r <= inner_rings; ++r )
					{
						const float shrink = static_cast<float>( r ) * 0.24f;
						std::vector<float> inner_poly;
						inner_poly.reserve( n * 2 );
						for ( std::size_t i = 0; i < n; ++i )
						{
							const math::vector3 ip{
								ring[ i ].x + ( center_3d.x - ring[ i ].x ) * shrink,
								ring[ i ].y + ( center_3d.y - ring[ i ].y ) * shrink,
								ring[ i ].z + ( center_3d.z - ring[ i ].z ) * shrink + 1.8f };
							const auto pi = visual_camera.project( ip );
							if ( visual_camera.projection_valid( pi ) )
							{
								inner_poly.push_back( pi.x );
								inner_poly.push_back( pi.y );
							}
						}
						if ( inner_poly.size( ) >= 6 )
						{
							const auto ia = static_cast<std::uint8_t>(
								std::clamp( static_cast<float>( out_col.a ) * ( 0.14f / static_cast<float>( r ) ) * alpha_scale, 0.0f, 255.0f ) );
							draw_list.convex_filled( inner_poly, xdraw::color{ out_col.r, out_col.g, out_col.b, ia } );
						}
					}
				}

				// Layer 2: 3D rising translucent gradient flame curtain walls
				const auto wall_bot_a = static_cast<std::uint8_t>(
					std::clamp( std::max( static_cast<float>( fill_col.a ) * 1.45f, static_cast<float>( out_col.a ) * 0.42f ) * alpha_scale, 0.0f, 185.0f ) );
				const auto wall_bot = xdraw::color{
					static_cast<std::uint8_t>( ( int( fill_col.r ) + int( out_col.r ) ) / 2 ),
					static_cast<std::uint8_t>( ( int( fill_col.g ) + int( out_col.g ) ) / 2 ),
					static_cast<std::uint8_t>( ( int( fill_col.b ) + int( out_col.b ) ) / 2 ),
					wall_bot_a };
				const auto wall_top = xdraw::color{ out_col.r, out_col.g, out_col.b, 0 };
				const auto base_line_col = xdraw::color{
					out_col.r, out_col.g, out_col.b,
					static_cast<std::uint8_t>( static_cast<float>( out_col.a ) * alpha_scale ) };
				const auto top_line_col = xdraw::color{
					out_col.r, out_col.g, out_col.b,
					static_cast<std::uint8_t>( static_cast<float>( out_col.a ) * 0.32f * alpha_scale ) };
				const auto rib_col = xdraw::color{
					out_col.r, out_col.g, out_col.b,
					static_cast<std::uint8_t>( static_cast<float>( out_col.a ) * 0.20f * alpha_scale ) };

				for ( std::size_t i = 0; i < n; ++i )
				{
					const std::size_t j = ( i + 1 ) % n;
					if ( bot_ok[ i ] && bot_ok[ j ] )
					{
						if ( top_ok[ i ] && top_ok[ j ] )
						{
							draw_list.quad_filled_gradient(
								bot_2d[ i ].x, bot_2d[ i ].y,
								bot_2d[ j ].x, bot_2d[ j ].y,
								top_2d[ j ].x, top_2d[ j ].y,
								top_2d[ i ].x, top_2d[ i ].y,
								wall_bot, wall_bot, wall_top, wall_top );

							draw_list.line( top_2d[ i ].x, top_2d[ i ].y, top_2d[ j ].x, top_2d[ j ].y,
											top_line_col, std::max( 1.0f, cfg.outline_thickness * 0.65f ) );
						}
						draw_list.line( bot_2d[ i ].x, bot_2d[ i ].y, bot_2d[ j ].x, bot_2d[ j ].y,
										base_line_col, cfg.outline_thickness );

						if ( ( i % 3 ) == 0 && top_ok[ i ] )
						{
							draw_list.line( bot_2d[ i ].x, bot_2d[ i ].y, top_2d[ i ].x, top_2d[ i ].y, rib_col, 1.0f );
						}
					}
				}

				// Layer 3: Glow pass on the 3D ground perimeter
				if ( cfg.glow.value && floor_poly.size( ) >= 6 )
				{
					auto& glow = xdraw::get_glow( );
					const auto ga = static_cast<std::uint8_t>(
						std::clamp( static_cast<float>( out_col.a ) * cfg.glow_strength * alpha_scale, 0.0f, 255.0f ) );
					const auto gfa = static_cast<std::uint8_t>(
						std::clamp( static_cast<float>( fill_col.a ) * cfg.glow_strength * 0.85f * alpha_scale, 0.0f, 255.0f ) );
					glow.convex_filled( floor_poly, xdraw::color{ fill_col.r, fill_col.g, fill_col.b, gfa } );
					glow.polyline( floor_poly, xdraw::color{ out_col.r, out_col.g, out_col.b, ga }, true,
								   cfg.outline_thickness + 2.2f );
				}
			}
		}
		else
		{
		std::vector<math::vector2> points;
		points.reserve( world_points.size( ) );

		for ( const auto& wp : world_points )
		{
			const auto projected = visual_camera.project( wp );

			if ( visual_camera.projection_valid( projected ) )
			{
				points.push_back( projected );
			}
		}

		if ( points.size( ) >= 3 )
		{
			std::ranges::sort( points, []( const math::vector2& a, const math::vector2& b ) {
				return a.x < b.x || ( a.x == b.x && a.y < b.y );
			} );

			std::vector<math::vector2> lower;
			std::vector<math::vector2> upper;

			for ( const auto& p : points )
			{
				while ( lower.size( ) >= 2 )
				{
					const auto& p1 = lower[ lower.size( ) - 2 ];
					const auto& p2 = lower[ lower.size( ) - 1 ];

					if ( ( p2.x - p1.x ) * ( p.y - p1.y ) - ( p2.y - p1.y ) * ( p.x - p1.x ) > 0.0f )
					{
						break;
					}

					lower.pop_back( );
				}

				lower.push_back( p );
			}

			for ( auto it = points.rbegin( ); it != points.rend( ); ++it )
			{
				while ( upper.size( ) >= 2 )
				{
					const auto& p1 = upper[ upper.size( ) - 2 ];
					const auto& p2 = upper[ upper.size( ) - 1 ];

					if ( ( p2.x - p1.x ) * ( it->y - p1.y ) - ( p2.y - p1.y ) * ( it->x - p1.x ) > 0.0f )
					{
						break;
					}

					upper.pop_back( );
				}

				upper.push_back( *it );
			}

			lower.pop_back( );
			upper.pop_back( );
			lower.insert( lower.end( ), upper.begin( ), upper.end( ) );

			if ( lower.size( ) >= 3 )
			{
				auto hx{ 0.0f };
				auto hy{ 0.0f };

				for ( const auto& p : lower )
				{
					hx += p.x;
					hy += p.y;
				}

				hx /= static_cast<float>( lower.size( ) );
				hy /= static_cast<float>( lower.size( ) );

				const auto alpha_scale = state.fade_alpha;
				const auto& outline_col = cfg.outline_color.value;
				const auto outline_a = static_cast<std::uint8_t>( static_cast<float>( outline_col.a ) * alpha_scale );
				const auto hull_span =
					std::span<const float>( reinterpret_cast<const float*>( lower.data( ) ), lower.size( ) * 2 );

				draw_list.polyline( hull_span, xdraw::color{ outline_col.r, outline_col.g, outline_col.b, outline_a },
									true, cfg.outline_thickness );

				if ( cfg.glow.value )
				{
					auto& glow = xdraw::get_glow( );
					const auto ga = static_cast<std::uint8_t>( static_cast<float>( outline_col.a ) * cfg.glow_strength *
															   alpha_scale );
					const auto glow_col = xdraw::color{ outline_col.r, outline_col.g, outline_col.b, ga };

					const auto& fill_col = cfg.fill_color.value;
					const auto fa =
						static_cast<std::uint8_t>( static_cast<float>( fill_col.a ) * cfg.glow_strength * alpha_scale );

					constexpr auto ring_count{ 8 };

					for ( auto r = 0; r < ring_count; ++r )
					{
						const auto t = static_cast<float>( r ) / static_cast<float>( ring_count );
						const auto alpha = static_cast<std::uint8_t>( static_cast<float>( fa ) * ( 1.0f - t ) );

						if ( alpha == 0 )
						{
							continue;
						}

						std::vector<math::vector2> shrunk( lower.size( ) );

						for ( auto i = 0u; i < lower.size( ); ++i )
						{
							shrunk[ i ].x = lower[ i ].x + ( hx - lower[ i ].x ) * t;
							shrunk[ i ].y = lower[ i ].y + ( hy - lower[ i ].y ) * t;
						}

						const auto span = std::span<const float>( reinterpret_cast<const float*>( shrunk.data( ) ),
																  shrunk.size( ) * 2 );
						glow.convex_filled( span, xdraw::color{ fill_col.r, fill_col.g, fill_col.b, alpha } );
					}

					glow.polyline( hull_span, glow_col, true, cfg.outline_thickness + 2.0f );
				}
			}
		}
		}

		const auto& ind_cfg = settings::g_esp.m_projectile.m_overlay.m_indicator.get_group( 2 );
		if ( ind_cfg.enabled.value )
		{
			if ( active_count > 0 )
			{
				state.last_avg_pos = avg_pos * ( 1.0f / static_cast<float>( active_count ) );
			}

			if ( state.last_avg_pos.length_sqr( ) > 0.0f )
			{
				const auto indicator_pos = state.last_avg_pos;
				const auto fire_lifetime = entity.lifetime;
				const auto elapsed =
					std::chrono::duration<float>( std::chrono::steady_clock::now( ) - state.spawn_time ).count( );
				const auto remaining = std::max( 0.0f, fire_lifetime - elapsed );
				const auto frac = std::clamp( remaining / fire_lifetime, 0.0f, 1.0f );

				const auto target_proj = visual_camera.project_full( indicator_pos );
				const auto anchor_proj = visual_camera.project_full(
					indicator_pos + math::vector3{ 0.0f, 0.0f, detail::anchor_world_offset_z } );

				const auto [ screen_w, screen_h ] = xdraw::viewport_size( );
				const auto sw = static_cast<float>( screen_w );
				const auto sh = static_cast<float>( screen_h );
				const auto center_x = sw * 0.5f;
				const auto center_y = sh * 0.5f;

				constexpr auto half_pi{ std::numbers::pi_v<float> * 0.5f };

				float icx{ }, icy{ };
				float dir_angle{ };

				if ( anchor_proj.on_screen && target_proj.w > 0.0f )
				{
					icx = anchor_proj.screen.x;
					icy = anchor_proj.screen.y;

					const auto dx = target_proj.screen.x - icx;
					const auto dy = target_proj.screen.y - icy;
					const auto len = std::sqrtf( dx * dx + dy * dy );

					dir_angle = len > 0.1f ? std::atan2f( dy, dx ) : half_pi;
				}
				else
				{
					auto dx = target_proj.screen.x - center_x;
					auto dy = target_proj.screen.y - center_y;

					if ( target_proj.w <= 0.0f )
					{
						dx = -dx;
						dy = -dy;
					}

					const auto len = std::sqrtf( dx * dx + dy * dy );
					if ( len >= 1.0f )
					{
						dx /= len;
						dy /= len;

						auto t_min = std::numeric_limits<float>::max( );

						if ( std::fabsf( dx ) > 0.001f )
						{
							const auto t_left = ( detail::edge_padding - center_x ) / dx;
							const auto t_right = ( sw - detail::edge_padding - center_x ) / dx;

							if ( t_left > 0.0f )
							{
								t_min = std::fminf( t_min, t_left );
							}

							if ( t_right > 0.0f )
							{
								t_min = std::fminf( t_min, t_right );
							}
						}

						if ( std::fabsf( dy ) > 0.001f )
						{
							const auto t_top = ( detail::edge_padding - center_y ) / dy;
							const auto t_bottom = ( sh - detail::edge_padding - center_y ) / dy;

							if ( t_top > 0.0f )
							{
								t_min = std::fminf( t_min, t_top );
							}

							if ( t_bottom > 0.0f )
							{
								t_min = std::fminf( t_min, t_bottom );
							}
						}

						const auto edge_x =
							std::clamp( center_x + dx * t_min, detail::edge_padding, sw - detail::edge_padding );
						const auto edge_y =
							std::clamp( center_y + dy * t_min, detail::edge_padding, sh - detail::edge_padding );

						dir_angle = std::atan2f( dy, dx );
						icx = edge_x - std::cosf( dir_angle ) * detail::arrow_tip_r;
						icy = edge_y - std::sinf( dir_angle ) * detail::arrow_tip_r;

						this->add_indicator( middle_draw_list, icx, icy, dir_angle, true, frac, state.fade_alpha, true,
											 ind_cfg );
					}

					return;
				}

				this->add_indicator( middle_draw_list, icx, icy, dir_angle, true, frac, state.fade_alpha, true,
									 ind_cfg );
			}
		}
	}

	namespace {
		inferno_overlay live;
	}
	void inferno_overlay::draw( xdraw::draw_list& list, xdraw::draw_list& middle,
								std::span<const inferno_frame> frames )
	{
		if ( !settings::g_esp.m_projectile.m_overlay.is_active( 5 ) || !visual_camera.valid )
		{
			clear( );
			return;
		}
		std::erase_if( m_inferno_states, [ & ]( const auto& item ) {
			return std::ranges::none_of( frames, [ & ]( const auto& frame ) { return frame.handle == item.first; } );
		} );
		for ( const auto& frame : frames )
		{
			if ( frame.count < 0 || frame.count > 64 || !std::isfinite( frame.lifetime ) || frame.lifetime <= 0 )
			{
				continue;
			}
			add_inferno( list, middle, frame, settings::g_esp.m_projectile.m_overlay.m_infernos );
		}
	}
	void draw_infernos( xdraw::draw_list& list, xdraw::draw_list& middle, std::span<const inferno_frame> frames )
	{
		live.draw( list, middle, frames );
	}

	void reset_infernos( )
	{
		live.clear( );
	}
	void clear_infernos( )
	{
		live.clear( );
		detail::fire = { };
	}
} // namespace velocity::game
