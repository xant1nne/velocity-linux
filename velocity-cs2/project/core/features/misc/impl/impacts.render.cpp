
// ================================================================================
// TG Links: bot=t.me/imguisource_bot main=t.me/ImGui_Source_FIXNEY extra=t.me/il2cpp_src
// ================================================================================

#include <core/features/misc/impacts.hpp>
#include <core/features/misc/shot_logs.hpp>
#include <core/systems/particles.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/memory/memory.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <external/xdraw/xdraw.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <chrono>
#include <format>
#include <external/xdraw/xui/xui.hpp>
#include <utilities/logging/logging.hpp>
#include <utilities/debug_log.hpp>
namespace features::misc {
	namespace {
		std::shared_ptr<xdraw::texture> hit_icon, miss_icon;

		struct active_death_fx {
			math::vector3 pos;
			float start_time;
			int style;
			xdraw::color col;
			std::uint32_t seed;
		};
		std::vector<active_death_fx> death_fx_list;

		void render_death_effects( xdraw::draw_list& draw_list, float time )
		{
			if ( death_fx_list.empty( ) ) return;
			const auto [ sw, sh ] = xdraw::viewport_size( );
			auto& glow = xdraw::get_glow( );
			auto w2s = [&]( const math::vector3& p ) -> std::optional<math::vector2> {
				const auto s = velocity::game::visual_camera.project( p );
				if ( !std::isfinite( s.x ) || !std::isfinite( s.y ) || ( s.x == 0.0f && s.y == 0.0f ) ||
					 s.x < -float( sw ) || s.x > float( sw ) * 2.0f || s.y < -float( sh ) || s.y > float( sh ) * 2.0f )
					return std::nullopt;
				return s;
			};

			std::erase_if( death_fx_list, [&]( const active_death_fx& fx ) {
				return time < fx.start_time || ( time - fx.start_time ) >= 1.45f;
			} );

			for ( const auto& fx : death_fx_list )
			{
				const float age = std::clamp( time - fx.start_time, 0.0f, 1.45f );
				const float t = age / 1.45f;
				const float inv = 1.0f - t;
				const float fade = inv * inv;
				const auto a_main = static_cast<std::uint8_t>( std::clamp( fx.col.a * fade, 0.0f, 255.0f ) );
				if ( a_main < 2 ) continue;
				const auto col_main = fx.col.alpha( a_main );
				const auto col_white = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( a_main * 0.9f ) };
				const auto col_glow = fx.col.alpha( static_cast<std::uint8_t>( a_main * 0.7f ) );

				std::uint32_t rng = fx.seed ^ 0x9e3779b9u;
				auto next_f = [&]() {
					rng = rng * 1664525u + 1013904223u;
					return static_cast<float>( ( rng >> 8 ) & 0xffffu ) / 65535.0f;
				};

				if ( fx.style == 1 )
				{
					// Lightning Strike: sky-to-victim jagged 3D electric bolt + impact shockwave
					const float bolt_fade = std::clamp( 1.0f - age / 0.65f, 0.0f, 1.0f );
					if ( bolt_fade > 0.02f )
					{
						constexpr int segs = 12;
						math::vector3 prev = { fx.pos.x + ( next_f( ) - 0.5f ) * 60.0f,
											   fx.pos.y + ( next_f( ) - 0.5f ) * 60.0f, fx.pos.z + 360.0f };
						const auto ba = static_cast<std::uint8_t>( 255.0f * bolt_fade );
						for ( int s = 1; s <= segs; ++s )
						{
							const float frac = static_cast<float>( s ) / static_cast<float>( segs );
							const float jitter = ( 1.0f - frac ) * 22.0f;
							math::vector3 cur = ( s == segs )
													? fx.pos
													: math::vector3{
														  fx.pos.x + ( next_f( ) - 0.5f ) * jitter * 2.0f,
														  fx.pos.y + ( next_f( ) - 0.5f ) * jitter * 2.0f,
														  fx.pos.z + 360.0f * ( 1.0f - frac ) };
							const auto p0 = w2s( prev );
							const auto p1 = w2s( cur );
							if ( p0 && p1 )
							{
								glow.line( p0->x, p0->y, p1->x, p1->y, fx.col.alpha( ba ), 6.5f );
								draw_list.line( p0->x, p0->y, p1->x, p1->y, xdraw::color{ 245, 250, 255, ba }, 2.2f );
							}
							prev = cur;
						}
					}
					// Ground electric ring
					const float rad = 10.0f + 78.0f * std::sqrt( t );
					constexpr int ring_n = 28;
					for ( int i = 0; i < ring_n; ++i )
					{
						const float a0 = ( 6.2831853f * i ) / ring_n;
						const float a1 = ( 6.2831853f * ( i + 1 ) ) / ring_n;
						const auto p0 = w2s( { fx.pos.x + std::cos( a0 ) * rad, fx.pos.y + std::sin( a0 ) * rad, fx.pos.z + 2.0f } );
						const auto p1 = w2s( { fx.pos.x + std::cos( a1 ) * rad, fx.pos.y + std::sin( a1 ) * rad, fx.pos.z + 2.0f } );
						if ( p0 && p1 )
						{
							glow.line( p0->x, p0->y, p1->x, p1->y, col_glow, 3.5f );
							draw_list.line( p0->x, p0->y, p1->x, p1->y, col_main, 1.5f );
						}
					}
				}
				else if ( fx.style == 2 )
				{
					// Shockwave Nova: dual expanding 3D rings + rising vertical halo + radial burst rays
					const float rad1 = 8.0f + 95.0f * std::pow( t, 0.65f );
					const float rad2 = 4.0f + 62.0f * std::pow( t, 0.85f );
					const float z_rise = fx.pos.z + 4.0f + t * 48.0f;
					constexpr int ring_n = 32;
					for ( int i = 0; i < ring_n; ++i )
					{
						const float a0 = ( 6.2831853f * i ) / ring_n;
						const float a1 = ( 6.2831853f * ( i + 1 ) ) / ring_n;
						const auto p0 = w2s( { fx.pos.x + std::cos( a0 ) * rad1, fx.pos.y + std::sin( a0 ) * rad1, fx.pos.z + 2.0f } );
						const auto p1 = w2s( { fx.pos.x + std::cos( a1 ) * rad1, fx.pos.y + std::sin( a1 ) * rad1, fx.pos.z + 2.0f } );
						if ( p0 && p1 )
						{
							glow.line( p0->x, p0->y, p1->x, p1->y, col_glow, 4.0f );
							draw_list.line( p0->x, p0->y, p1->x, p1->y, col_white, 1.6f );
						}
						const auto q0 = w2s( { fx.pos.x + std::cos( a0 ) * rad2, fx.pos.y + std::sin( a0 ) * rad2, z_rise } );
						const auto q1 = w2s( { fx.pos.x + std::cos( a1 ) * rad2, fx.pos.y + std::sin( a1 ) * rad2, z_rise } );
						if ( q0 && q1 )
						{
							draw_list.line( q0->x, q0->y, q1->x, q1->y, col_main, 1.2f );
						}
					}
				}
				else if ( fx.style == 3 )
				{
					// Soul Ascension: 3 glowing spiral ribbons + rising light orbs ascending skyward
					for ( int strand = 0; strand < 3; ++strand )
					{
						const float base_ang = strand * 2.0943951f;
						math::vector3 prev{ };
						bool has_prev = false;
						for ( int k = 0; k < 14; ++k )
						{
							const float u = static_cast<float>( k ) / 13.0f;
							const float z = fx.pos.z + ( t * 110.0f ) + u * 55.0f;
							const float r = ( 18.0f - u * 10.0f ) * ( 0.6f + 0.4f * inv );
							const float ang = base_ang + t * 7.5f + u * 4.2f;
							const math::vector3 pt{ fx.pos.x + std::cos( ang ) * r, fx.pos.y + std::sin( ang ) * r, z };
							if ( has_prev )
							{
								const auto p0 = w2s( prev );
								const auto p1 = w2s( pt );
								if ( p0 && p1 )
								{
									const auto sa = static_cast<std::uint8_t>( a_main * ( 1.0f - u * 0.7f ) );
									glow.line( p0->x, p0->y, p1->x, p1->y, fx.col.alpha( sa ), 3.5f );
									draw_list.line( p0->x, p0->y, p1->x, p1->y, xdraw::color{ 255, 255, 255, sa }, 1.3f );
								}
							}
							prev = pt;
							has_prev = true;
						}
					}
					if ( const auto orb = w2s( { fx.pos.x, fx.pos.y, fx.pos.z + 24.0f + t * 135.0f } ) )
					{
						glow.circle_filled( orb->x, orb->y, 12.0f * inv + 3.0f, col_glow );
						draw_list.circle_filled( orb->x, orb->y, 4.5f * inv + 1.5f, col_white );
					}
				}
				else if ( fx.style == 4 )
				{
					// Shatter Explosion: 20 glowing 3D shards bursting outward with gravity
					for ( int i = 0; i < 20; ++i )
					{
						const float yaw = next_f( ) * 6.2831853f;
						const float pitch = ( next_f( ) - 0.15f ) * 1.4f;
						const float spd = 45.0f + next_f( ) * 115.0f;
						const math::vector3 vel{
							std::cos( yaw ) * std::cos( pitch ) * spd,
							std::sin( yaw ) * std::cos( pitch ) * spd,
							std::sin( pitch ) * spd + 55.0f
						};
						const math::vector3 p_now{
							fx.pos.x + vel.x * age,
							fx.pos.y + vel.y * age,
							fx.pos.z + 32.0f + vel.z * age - 190.0f * age * age
						};
						const math::vector3 p_tail{
							p_now.x - vel.x * 0.055f,
							p_now.y - vel.y * 0.055f,
							p_now.z - ( vel.z - 380.0f * age ) * 0.055f
						};
						const auto s0 = w2s( p_now );
						const auto s1 = w2s( p_tail );
						if ( s0 && s1 )
						{
							glow.line( s0->x, s0->y, s1->x, s1->y, col_glow, 4.0f );
							draw_list.line( s0->x, s0->y, s1->x, s1->y, col_white, 1.8f );
						}
					}
				}
			}
		}
	} // namespace
	void impacts::reset_render_resources( )
	{
		hit_icon.reset( );
		miss_icon.reset( );
		death_fx_list.clear( );
		m_strikes.clear( );
		m_weapon_owner = 0;
	}
	float impacts::weapon_lightning_strength( std::uint32_t pawn )
	{
		const auto& cfg = settings::g_misc.m_impacts;
		const float duration = std::clamp( cfg.weapon_duration.value, .2f, 3.f );
		const float age = std::chrono::duration<float>( kill_lightning::clock::now( ) - m_weapon_hit ).count( );
		if ( !pawn || pawn != m_weapon_owner || !cfg.weapon_lightning.value ||
			 !std::isfinite( duration ) || age < 0.f || age >= duration )
		{
			m_weapon_owner = 0;
			return 0.f;
		}
		const float u = age / duration;
		const float flicker = .78f + .14f * std::cos( age * 49.f ) + .08f * std::cos( age * 106.f );
		return ( 1.f - u * u ) * flicker;
	}
	bool impacts::active( bool world_only ) const
	{
		return !m_bullet_impacts.empty( ) || !m_buffered_impacts.empty( ) || !m_bullet_tracers.empty( ) ||
			   !m_bullet_sparks.empty( ) || !death_fx_list.empty( ) || !m_strikes.empty( ) ||
			   std::any_of( m_pending_bullets.begin( ), m_pending_bullets.end( ),
							[]( const auto& entry ) { return entry.state.load( std::memory_order_acquire ) == 2; } ) ||
			   ( !world_only && !m_logs.empty( ) ) || m_hit_effect_time > 0.f || !m_hitmarkers.empty( ) ||
			   std::any_of( m_pending.begin( ), m_pending.end( ),
							[]( const auto& entry ) { return entry.state.load( std::memory_order_acquire ) == 2; } );
	}
	void impacts::on_render( xdraw::draw_list& draw_list )
	{
		const auto& cfg = settings::g_misc.m_impacts;

		auto& markers = m_hitmarkers;
		const auto local = velocity::game::latest_local_player( );
		const auto now = local ? local->current_time : std::nullopt;
		const auto time = now.value_or( 0.f );
		// The sound plays in real time. Use one timestamp for drawing and triggering contact.
		const auto frame = kill_lightning::clock::now( );
		hitmarker pending;
		while ( pop( pending ) )
		{
			if ( local && now && pending.local_pawn == local->pawn_handle && pending.time <= time )
			{
				if ( pending.precise && pending.damage == 0 )
				{
					if ( m_reports.size( ) == 32 )
					{
						m_reports.erase( m_reports.begin( ) );
					}
					m_reports.push_back( pending );
					continue;
				}
				if ( pending.show_log && cfg.hit_log.value )
				{

					if ( pending.console_log && cfg.console_log.value )
					{
						( void )logging::console::print_game_raw( pending.data.message( ) );
					}
					add_hit_log( pending.data );
				}
				if ( pending.strike_target && cfg.kill_lightning.value && !local->in_cinematic &&
					 time - pending.time < kill_lightning::lifetime && std::isfinite( pending.strike_target->length_sqr( ) ) )
				{
					if ( m_strikes.size( ) >= 8 )
					{
						m_strikes.erase( m_strikes.begin( ) );
					}
					m_strikes.emplace_back( *pending.strike_target, time, pending.local_pawn, pending.victim_pawn, frame );
				}
				if ( pending.death_effect && cfg.death_effect.value && !local->in_cinematic )
				{
					const auto& color = cfg.death_effect_color.value;
					const int dstyle = std::clamp( cfg.death_effect_style.value, 0, 4 );
					if ( dstyle == 0 )
					{
						( void )systems::particles::submit( { systems::particles::effect::death,
															  { },
															  { },
															  { float( color.r ), float( color.g ), float( color.b ) },
															  1.f,
															  pending.time,
															  pending.local_pawn,
															  pending.victim_pawn } );
					}
					else
					{
						math::vector3 feet_pos = pending.position;
						bool got_feet = false;
						if ( pending.victim_pawn )
						{
							const auto ents = velocity::game::runtime_entities( );
							const auto* pl = velocity::game::current_player_bindings( );
							if ( ents && pl && pl->scene && pl->origin )
							{
								if ( const auto vrec = ents->by_handle( pending.victim_pawn ) )
								{
									const auto node = memory::safe_read<std::uintptr_t>( vrec->object + pl->scene ).value_or( 0 );
									if ( node )
									{
										if ( const auto orig = memory::safe_read<math::vector3>( node + pl->origin );
											 orig && std::isfinite( orig->x ) && std::isfinite( orig->y ) && std::isfinite( orig->z ) )
										{
											feet_pos = *orig;
											got_feet = true;
										}
									}
								}
							}
						}
						if ( !got_feet )
						{
							feet_pos.z -= ( pending.data.hitgroup == 1 ) ? 60.0f : 42.0f;
						}
						if ( death_fx_list.size( ) >= 16 ) death_fx_list.erase( death_fx_list.begin( ) );
						death_fx_list.push_back( { feet_pos, time, dstyle, color,
												   static_cast<std::uint32_t>( pending.victim_pawn * 2654435761u ) ^
													   static_cast<std::uint32_t>( time * 1000.0f ) } );
					}
				}
				if ( pending.death_sound && cfg.death_sound.value )
				{
					( void )play_sound( int( cfg.death_sound_type.value ), cfg.death_sound_volume.value,
										cfg.custom_death_sound.value );
				}
				if ( pending.hit_sound && cfg.hit_sound.value )
				{
					( void )play_sound( int( cfg.hit_sound_type.value ), cfg.hit_sound_volume.value,
										cfg.custom_hit_sound.value );
				}
				if ( pending.show_marker && cfg.hit_marker.value )
				{
					markers.push_back( pending );
				}
				if ( pending.show_effect && cfg.weapon_lightning.value && !local->in_cinematic && local->alive( ) )
				{
					m_weapon_hit = frame;
					m_weapon_owner = pending.local_pawn;
				}
				if ( pending.show_effect && cfg.hit_effect.value )
				{
					m_hit_effect_time = pending.time;
					m_effect_pawn = pending.local_pawn;
				}
			}
		}
		render_bullet_impact_overlays( draw_list, time, local && now && !local->in_cinematic ? local->pawn_handle : 0 );
		if ( !local || !now || local->in_cinematic )
		{
			markers.clear( );
			m_strikes.clear( );
			m_weapon_owner = 0;
			m_reports.clear( );
			m_logs.clear( );
			m_hit_effect_time = 0.f;
			return;
		}
		if ( !cfg.hit_marker.value )
		{
			markers.clear( );
		}
		if ( m_effect_pawn != local->pawn_handle )
		{
			m_hit_effect_time = 0.f;
		}
		std::erase_if( m_strikes, [ & ]( const auto& bolt ) {
			return !cfg.kill_lightning.value || bolt.pawn != local->pawn_handle || bolt.time > time ||
				   bolt.age_at( frame ) >= kill_lightning::lifetime;
		} );
		bool thunder = false;
		for ( auto& bolt : m_strikes )
		{
			const float age = bolt.age_at( frame );
			const auto tint = settings::effect_tones::resolve( cfg.lightning_tone.value, cfg.lightning_color.value );
			bolt.draw( draw_list, age, tint, cfg.hide_ring.value ? 0.f : cfg.ring_radius.value );
			if ( bolt.consume_contact( age ) ) thunder = true;
		}
		if ( thunder && !cfg.mute_thunder.value )
		{
			( void )play_sound( int( settings::misc::impacts::sound_type::thunder ), cfg.thunder_volume.value, { } );
		}
		render_hit_effect( draw_list, time );
		render_death_effects( draw_list, time );
		std::erase_if( m_reports, [ & ]( const auto& report ) {
			return !cfg.hit_marker.value || report.local_pawn != local->pawn_handle || report.time > time ||
				   time - report.time >= .5f;
		} );
		for ( auto& marker : markers )
		{
			if ( marker.local_pawn == local->pawn_handle && marker.time <= time )
			{
				( void )match_position( marker, m_reports );
			}
		}
		std::erase_if( markers, [ & ]( const hitmarker& marker ) {
			return marker.local_pawn != local->pawn_handle || marker.time > time;
		} );
		std::stable_sort( markers.begin( ), markers.end( ),
						  []( const auto& a, const auto& b ) { return a.time < b.time; } );
		if ( markers.size( ) > 10 )
		{
			markers.erase( markers.begin( ), markers.end( ) - 10 );
		}

		for ( auto it = markers.begin( ); it != markers.end( ); )
		{
			const auto duration =
				( std::isfinite( cfg.hit_marker_duration.value ) ? std::clamp( cfg.hit_marker_duration.value, .1f, 5.f )
																 : 2.5f );
			const auto elapsed = time - it->time;

			if ( elapsed > duration )
			{
				it = markers.erase( it );
				continue;
			}
			if ( !it->precise )
			{
				++it;
				continue;
			}

			const auto screen = velocity::game::visual_camera.project_full( it->position );
			if ( !screen.on_screen )
			{
				++it;
				continue;
			}
			const auto progress = elapsed / duration;

			const auto ease_out = 1.0f - ( progress * progress );
			const auto alpha = static_cast<std::uint8_t>( ease_out * 255.0f );
			const auto color = xdraw::color( cfg.hit_marker_color.value.r, cfg.hit_marker_color.value.g,
											 cfg.hit_marker_color.value.b, alpha );

			const auto x = screen.screen.x, y = screen.screen.y;

			const auto show_classic = cfg.hit_marker_type == settings::misc::impacts::marker_type::classic ||
									  cfg.hit_marker_type == settings::misc::impacts::marker_type::both;
			const auto show_damage = cfg.hit_marker_type == settings::misc::impacts::marker_type::damage ||
									 cfg.hit_marker_type == settings::misc::impacts::marker_type::both;

			auto size{ 0.0f };
			auto gap{ 0.0f };

			if ( show_classic )
			{
				const auto expand_progress = std::min( elapsed * 20.0f, 1.0f );
				const auto ease_expand = 1.0f - std::pow( 1.0f - expand_progress, 4.0f );

				const auto base_size{ 10.0f };
				const auto base_gap{ 3.0f };
				const auto expand_amount = 6.0f * ( 1.0f - ease_expand );

				size = base_size + expand_amount;
				gap = base_gap + expand_amount * 0.3f;
			}

			constexpr auto thickness{ 1.25f };

			auto draw_arm = [ & ]( xdraw::draw_list& target, float x1, float y1, float x2, float y2, xdraw::color col,
								   float thick ) {
				const auto dx = x2 - x1;
				const auto dy = y2 - y1;
				const auto len = std::sqrt( dx * dx + dy * dy );

				if ( len < 0.001f )
				{
					return;
				}

				const auto col_clear = xdraw::color{ col.r, col.g, col.b, 0 };
				const auto mx = ( x1 + x2 ) * 0.5f;
				const auto my = ( y1 + y2 ) * 0.5f;

				const float pts[]{ x1, y1, mx, my, x2, y2 };
				const xdraw::color cols[]{ col_clear, col, col };

				target.polyline_gradient( pts, cols, false, thick );
								   };

			auto damage_text = std::string{ };
			auto draw_x{ 0.0f };
			auto draw_y{ 0.0f };

			if ( show_damage )
			{
				const auto base_offset = show_classic ? 20.0f : 0.0f;

				damage_text = std::to_string( it->damage );
				const auto [ text_w, text_h ] = xdraw::measure_text( damage_text );

				const auto text_x = x - text_w * 0.5f;
				const auto text_y = y - base_offset - text_h * 0.5f;

				const auto shake_progress = std::max( 0.0f, 1.0f - elapsed * 8.0f );
				const auto shake_x = std::sin( elapsed * 50.0f ) * shake_progress * 3.0f;
				const auto shake_y = std::cos( elapsed * 45.0f ) * shake_progress * 2.0f;

				draw_x = text_x + shake_x;
				draw_y = text_y + shake_y;
			}

			if ( cfg.hit_marker_glow && alpha > 0 )
			{
				auto& glow = xdraw::get_glow( );
				const auto glow_a = static_cast<std::uint8_t>(
					( std::isfinite( cfg.hit_marker_glow_strength.value )
						  ? std::clamp( static_cast<float>( alpha ) * cfg.hit_marker_glow_strength.value, 0.f, 255.f )
						  : 0.f ) );
				const auto glow_col = xdraw::color{ cfg.hit_marker_color.value.r, cfg.hit_marker_color.value.g,
													cfg.hit_marker_color.value.b, glow_a };

				if ( show_classic )
				{
					for ( auto t = 0; t < 3; ++t )
					{
						const auto glow_thick = thickness + 1.0f + static_cast<float>( t ) * 2.0f;

						draw_arm( glow, x - size, y - size, x - gap, y - gap, glow_col, glow_thick );
						draw_arm( glow, x + size, y - size, x + gap, y - gap, glow_col, glow_thick );
						draw_arm( glow, x - size, y + size, x - gap, y + gap, glow_col, glow_thick );
						draw_arm( glow, x + size, y + size, x + gap, y + gap, glow_col, glow_thick );
					}
				}

				if ( show_damage )
				{
					glow.text( draw_x, draw_y, damage_text, glow_col );
				}
			}

			if ( show_classic )
			{
				draw_arm( draw_list, x - size, y - size, x - gap, y - gap, color, thickness );
				draw_arm( draw_list, x + size, y - size, x + gap, y - gap, color, thickness );
				draw_arm( draw_list, x - size, y + size, x - gap, y + gap, color, thickness );
				draw_arm( draw_list, x + size, y + size, x + gap, y + gap, color, thickness );
			}

			if ( show_damage )
			{
				draw_list.text( draw_x, draw_y, damage_text, color );
			}

			++it;
		}
	}

	void impacts::add_hit_log( const hit_data& data )
	{
		if ( data.damage <= 0 || !settings::g_misc.m_impacts.hit_log.value )
		{
			return;
		}
		log entry;
		entry.time = data.time;
		const auto duration = settings::g_misc.m_impacts.hit_log_duration.value;
		entry.duration = std::isfinite( duration ) ? std::clamp( duration, .5f, 10.f ) : 3.5f;
		const auto now =
			std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
		if ( !std::isfinite( entry.time ) || entry.time > now || now - entry.time > entry.duration )
		{
			return;
		}
		entry.offset.set_stiffness( 180.f );
		entry.offset.set_damping( 16.f );
		entry.offset.snap( -150.f );
		entry.offset.set_target( 0.f );
		entry.alpha.fade_in( .15f );
		const auto append = [ & ]( std::string text, bool accent ) {
			const auto [ w, h ] = xdraw::measure_text( text );
			entry.width += w;
			entry.height = std::max( entry.height, h );
			entry.spans.push_back( { std::move( text ), accent, w } );
		};
		const std::string player( data.name.data( ), strnlen( data.name.data( ), data.name.size( ) ) );
		if ( data.weapon == hit_data::weapon_type::taser )
		{
			append( "zapped the fuck out of ", false );
			append( player, true );
		}
		else
		{
			append( data.weapon == hit_data::weapon_type::knife ? "knifed " : "hit ", false );
			append( player, true );
			append( " for ", false );
			append( std::to_string( data.damage ), true );
			if ( data.weapon == hit_data::weapon_type::knife )
			{
				append( std::format( " ({} remaining)", data.health ), false );
			}
			else
			{
				append( " in ", false );
				append( data.hitgroup_name( ), true );
				if ( data.expected_hitgroup >= 0 ) append( std::format( ", {} was expected ({})", velocity::game::hitgroup_to_name( data.expected_hitgroup ), data.expected_reason ), false );
			}
		}
		m_logs.insert( m_logs.begin( ), std::move( entry ) );
		if ( m_logs.size( ) > 5 )
		{
			m_logs.pop_back( );
		}
	}
	void impacts::on_render_notifications( xdraw::draw_list& draw_list )
	{
		const auto shot_messages = g_shot_logs.drain( );
		if ( settings::g_misc.m_impacts.miss_log.value ) for ( const auto& message : shot_messages )
		{

			if ( settings::g_misc.m_impacts.console_log.value )
			{
				( void )logging::console::print_game_raw( message, true );
			}
			log entry;
			entry.time = std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
			const auto duration = settings::g_misc.m_impacts.miss_log_duration.value;
			entry.duration = std::isfinite( duration ) ? std::clamp( duration, .5f, 10.f ) : 4.5f;
			entry.is_miss = message.starts_with( "missed" );
			entry.offset.set_stiffness( 180.f ); entry.offset.set_damping( 16.f );
			entry.offset.snap( -150.f ); entry.offset.set_target( 0.f ); entry.alpha.fade_in( .15f );
			const auto append = [ & ]( std::string text, bool accent ) {
				const auto [ width, height ] = xdraw::measure_text( text.c_str( ) );
				entry.width += width; entry.height = std::max( entry.height, height );
				entry.spans.push_back( { std::move( text ), accent, width } );
			};
			if ( entry.is_miss && message.starts_with( "missed due to " ) ) { append( "missed due to ", false ); append( message.substr( 14 ), true ); }
			else append( message, false );
			m_logs.insert( m_logs.begin( ), std::move( entry ) );
			if ( m_logs.size( ) > 5 ) m_logs.pop_back( );
		}
		if ( !settings::g_misc.m_impacts.hit_log.value && !settings::g_misc.m_impacts.miss_log.value )
		{
			m_logs.clear( );
			return;
		}
		if ( m_logs.empty( ) )
		{
			return;
		}
		const auto time =
			std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
		const auto& s = xui::ctx( ).style;
		constexpr float h = 24.f, r = 8.f, inner_r = 6.f, inner_pad = 2.f, text_pad_x = 8.f;
		constexpr float text_nudge = .5f, icon_size = 20.f, icon_inner_pad = 4.f;
		static int hit_icon_w{ }, hit_icon_h{ };
		if ( !hit_icon ) hit_icon = xdraw::load_svg(
			R"(<svg width="12" height="12" viewBox="0 0 12 12" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M1.5 6C1.5 6.59095 1.6164 7.17611 1.84254 7.72208C2.06869 8.26804 2.40016 8.76412 2.81802 9.18198C3.23588 9.59984 3.73196 9.93131 4.27792 10.1575C4.82389 10.3836 5.40905 10.5 6 10.5C6.59095 10.5 7.17611 10.3836 7.72208 10.1575C8.26804 9.93131 8.76412 9.59984 9.18198 9.18198C9.59984 8.76412 9.93131 8.26804 10.1575 7.72208C10.3836 7.17611 10.5 6.59095 10.5 6C10.5 4.80653 10.0259 3.66193 9.18198 2.81802C8.33807 1.97411 7.19347 1.5 6 1.5C4.80653 1.5 3.66193 1.97411 2.81802 2.81802C1.97411 3.66193 1.5 4.80653 1.5 6Z" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/><path d="M4.5 7H7.5C7.5 7.39782 7.34196 7.77936 7.06066 8.06066C6.77936 8.34196 6.39782 8.5 6 8.5C5.60218 8.5 5.22064 8.34196 4.93934 8.06066C4.65804 7.77936 4.5 7.39782 4.5 7Z" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/><path d="M4.5 4L7.5 5.5" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/><path d="M4.5 5.5L7.5 4" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/></svg>)",
			1.0f, &hit_icon_w, &hit_icon_h );
		if ( !miss_icon ) miss_icon = xdraw::load_svg( R"(<svg width="12" height="12" viewBox="0 0 12 12" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M1.5 6C1.5 6.59095 1.6164 7.17611 1.84254 7.72208C2.06869 8.26804 2.40016 8.76412 2.81802 9.18198C3.23588 9.59984 3.73196 9.93131 4.27792 10.1575C4.82389 10.3836 5.40905 10.5 6 10.5C6.59095 10.5 7.17611 10.3836 7.72208 10.1575C8.26804 9.93131 8.76412 9.59984 9.18198 9.18198C9.59984 8.76412 9.93131 8.26804 10.1575 7.72208C10.3836 7.17611 10.5 6.59095 10.5 6C10.5 5.40905 10.3836 4.82389 10.1575 4.27792C9.93131 3.73196 9.59984 3.23588 9.18198 2.81802C8.76412 2.40016 8.26804 2.06869 7.72208 1.84254C7.17611 1.6164 6.59095 1.5 6 1.5C5.40905 1.5 4.82389 1.6164 4.27792 1.84254C3.73196 2.06869 3.23588 2.40016 2.81802 2.81802C2.40016 3.23588 2.06869 3.73196 1.84254 4.27792C1.6164 4.82389 1.5 5.40905 1.5 6Z" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/><path d="M7.25 8.02525C7.08706 7.85896 6.89258 7.72684 6.67794 7.63665C6.4633 7.54646 6.23282 7.5 6 7.5C5.76718 7.5 5.5367 7.54646 5.32206 7.63665C5.10742 7.72684 4.91294 7.85896 4.75 8.02525" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/><path d="M5 4.625C4.75 5.125 3.75 5.125 3.5 4.625" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/><path d="M8.5 4.625C8.25 5.125 7.25 5.125 7 4.625" stroke="#111111" stroke-linecap="round" stroke-linejoin="round"/></svg>)", 1.f );
		const auto inner_h = h - inner_pad * 2.f;
		float y_offset{ };
		for ( auto it = m_logs.begin( ); it != m_logs.end( ); )
		{
			const auto elapsed = time - it->time;
			const auto fade_start = it->duration * .8f;
			if ( elapsed > it->duration && it->alpha.finished( ) )
			{
				it = m_logs.erase( it );
				continue;
			}
			if ( elapsed > fade_start && !it->fading_out )
			{
				it->fading_out = true;
				it->alpha.fade_out( .5f );
			}
			it->offset.update( );
			it->alpha.update( );
			if ( !it->snapped && it->offset.settled( ) )
			{
				it->offset.snap( 0.f );
				it->snapped = true;
			}
			const auto alpha = it->alpha.alpha( );
			if ( alpha > .01f )
			{
				const auto scale_alpha = [ & ]( xdraw::color c ) {
					return c.alpha( static_cast<std::uint8_t>( c.a * alpha ) );
				};
				const auto accent = scale_alpha( it->is_miss ? xdraw::color{ 255, 100, 100, 255 } : s.accent );
				const auto dim = scale_alpha( it->is_miss ? xdraw::color{ 255, 100, 100, 82 } : s.text_dim );
				const auto text_pill_w = it->width + text_pad_x * 2.f;
				const auto total_w = inner_pad + icon_size + inner_pad + text_pill_w + inner_pad;
				const auto x = 15.f + ( it->snapped ? 0.f : it->offset.value( ) );
				const auto y = 15.f + y_offset;
				if ( elapsed <= fade_start )
				{
					draw_list.rect_filled_blurred( x, y, total_w, h, xdraw::corner_radius{ r } );
				}
				draw_list.rect_filled( x, y, total_w, h, scale_alpha( s.window_bg ), xdraw::corner_radius{ r } );
				draw_list.rect_filled( x + inner_pad, y + inner_pad, icon_size, inner_h, accent,
									   xdraw::corner_radius{ inner_r } );
				const auto& icon = it->is_miss ? miss_icon : hit_icon;
				if ( icon )
				{
					const auto size = icon_size - icon_inner_pad * 2.f;
					draw_list.image( std::floor( x + inner_pad + icon_inner_pad ),
									 std::floor( y + inner_pad + ( inner_h - size ) * .5f ), size, size,
									 icon.get( ), scale_alpha( s.checkbox_mark_icon ) );
				}
				const auto tp_x = x + inner_pad + icon_size + inner_pad;
				draw_list.rect_filled( tp_x, y + inner_pad, text_pill_w, inner_h, scale_alpha( s.child_bg ),
									   xdraw::corner_radius{ inner_r } );
				auto tx = tp_x + text_pad_x;
				const auto ty = y + ( h - it->height ) * .5f + text_nudge;
				for ( const auto& span : it->spans )
				{
					draw_list.text( tx, ty, span.text, span.accent ? accent : dim );
					tx += span.width;
				}
				y_offset += h + 3.f;
			}
			++it;
		}
	}

	void impacts::render_hit_effect( xdraw::draw_list& draw_list, float time )
	{
		const auto& cfg = settings::g_misc.m_impacts;

		if ( !cfg.hit_effect.value || !std::isfinite( cfg.hit_effect_duration.value ) ||
			 !std::isfinite( cfg.hit_effect_strength.value ) || time < m_hit_effect_time ||
			 this->m_hit_effect_time <= 0.0f )
		{
			m_hit_effect_time = 0.f;
			return;
		}

		const auto elapsed = time - this->m_hit_effect_time;
		const auto duration = std::clamp( cfg.hit_effect_duration.value, .1f, 5.f );

		if ( elapsed > duration )
		{
			this->m_hit_effect_time = 0.0f;
			return;
		}

		const auto progress = elapsed / duration;
		const auto fade_in = std::min( elapsed * 15.0f, 1.0f );
		const auto fade_in_smooth = 1.0f - std::pow( 1.0f - fade_in, 3.0f );
		const auto fade_out = 1.0f - std::pow( progress, 0.6f );
		const auto intensity =
			fade_in_smooth * fade_out * ( std::clamp( cfg.hit_effect_strength.value, 0.f, 100.f ) / 100.0f );

		const auto [ screen_w, screen_h ] = xdraw::viewport_size( );
		const auto sw = static_cast<float>( screen_w );
		const auto sh = static_cast<float>( screen_h );

		const auto r = cfg.hit_effect_color.value.r;
		const auto g = cfg.hit_effect_color.value.g;
		const auto b = cfg.hit_effect_color.value.b;

		constexpr auto band_count{ 32 };

		for ( auto i = 0; i < band_count; ++i )
		{
			const auto t = static_cast<float>( i ) / static_cast<float>( band_count - 1 );
			const auto size = 0.01f + t * 0.35f;
			const auto falloff = std::pow( 1.0f - t, 2.5f );
			const auto a = static_cast<std::uint8_t>( std::min( intensity * falloff * 280.0f, 255.0f ) );

			if ( a == 0 )
			{
				continue;
			}

			const auto edge = xdraw::color{ r, g, b, a };
			const auto clear = xdraw::color{ r, g, b, 0 };

			const auto tx = sw * size;
			const auto ty = sh * size;

			draw_list.rect_filled_gradient( 0.0f, 0.0f, tx, sh, edge, clear, clear, edge );
			draw_list.rect_filled_gradient( sw - tx, 0.0f, tx, sh, clear, edge, edge, clear );
			draw_list.rect_filled_gradient( 0.0f, 0.0f, sw, ty, edge, edge, clear, clear );
			draw_list.rect_filled_gradient( 0.0f, sh - ty, sw, ty, clear, clear, edge, edge );
		}
	}

	void impacts::render_bullet_impact_overlays( xdraw::draw_list& draw_list, float time, std::uint32_t pawn )
	{
		const auto& cfg = settings::g_misc.m_impacts;

		const bool overlay = cfg.bullet_impact_effect.value &&
							 cfg.bullet_impact_effect_type.value != settings::misc::impacts::bullet_impact_type::sparks;
		const bool sparks = cfg.bullet_impact_effect.value &&
							cfg.bullet_impact_effect_type.value != settings::misc::impacts::bullet_impact_type::overlay;
		bullet_impact pending;
		while ( pop( pending ) )
		{
			if ( pawn && pending.local_pawn == pawn && pending.time <= time && time - pending.time <= 10.f )
			{
				if ( sparks )
				{
					if ( m_bullet_sparks.size( ) == 64 )
					{
						m_bullet_sparks.erase( m_bullet_sparks.begin( ) );
					}
					const auto& sc = cfg.bullet_impact_effect_color_spark.value;
					const auto spark_seed = static_cast<std::uint32_t>( pending.order * 2654435761u ) ^
											static_cast<std::uint32_t>( std::abs( pending.position.x * 13.f + pending.position.y * 29.f ) );
					const float spark_dur = std::isfinite( cfg.bullet_impact_effect_duration.value )
												? std::clamp( cfg.bullet_impact_effect_duration.value * 0.5f, 0.35f, 2.0f )
												: 0.75f;
					m_bullet_sparks.push_back( { pending.position,
												 pending.time,
												 spark_dur,
												 std::clamp( cfg.bullet_spark_size.value, 0.5f, 4.0f ),
												 std::clamp( cfg.bullet_spark_style.value, 0, 3 ),
												 std::clamp( cfg.bullet_spark_count.value, 4, 24 ),
												 spark_seed,
												 sc.r, sc.g, sc.b, sc.a,
												 pawn } );
				}
				if ( m_buffered_impacts.size( ) == 128 )
				{
					m_buffered_impacts.erase( m_buffered_impacts.begin( ) );
				}
				m_buffered_impacts.push_back( pending );
			}
		}
		if ( !pawn || !std::isfinite( time ) || ( !overlay && !sparks && !cfg.bullet_tracers.value ) )
		{
			m_bullet_impacts.clear( );
			m_buffered_impacts.clear( );
			m_bullet_tracers.clear( );
			m_bullet_sparks.clear( );
			return;
		}
		const auto duration = std::isfinite( cfg.bullet_impact_effect_duration.value )
								  ? std::clamp( cfg.bullet_impact_effect_duration.value, .1f, 10.f )
								  : 2.5f;
		const auto stale = [ & ]( const bullet_impact& impact ) {
			return impact.local_pawn != pawn || impact.time > time || time - impact.time > duration;
		};
		std::erase_if( m_buffered_impacts, [ & ]( const bullet_impact& impact ) {
			return impact.local_pawn != pawn || impact.time > time ||
				   time - impact.time > ( cfg.bullet_tracers.value ? std::max( duration, .5f ) : duration );
		} );
		std::erase_if( m_bullet_impacts, stale );
		std::stable_sort( m_buffered_impacts.begin( ), m_buffered_impacts.end( ), []( const auto& a, const auto& b ) {
			return a.time != b.time ? a.time < b.time : a.order < b.order;
		} );
		std::size_t consumed = 0;
		while ( consumed < m_buffered_impacts.size( ) && m_buffered_impacts[ consumed ].time < time )
		{
			auto end = consumed + 1;
			while ( end < m_buffered_impacts.size( ) &&
					m_buffered_impacts[ end ].time == m_buffered_impacts[ consumed ].time )
			{
				++end;
			}
			auto group = std::span( m_buffered_impacts ).subspan( consumed, end - consumed );
			if ( correct_impacts( group ) )
			{
				if ( cfg.bullet_tracers.value )
				{
					const auto tracer_duration = std::isfinite( cfg.bullet_tracer_duration.value )
													 ? std::clamp( cfg.bullet_tracer_duration.value, .1f, 5.f )
													 : .5f;
					if ( m_bullet_tracers.size( ) == 64 )
					{
						m_bullet_tracers.erase( m_bullet_tracers.begin( ) );
					}
					const auto& tc = cfg.bullet_tracer_color.value;
					const auto t_seed = static_cast<std::uint32_t>( group.front( ).order * 2246822519u ) ^
										static_cast<std::uint32_t>( std::abs( group.back( ).position.x * 17.f + group.back( ).position.z * 31.f ) );
					m_bullet_tracers.push_back( { group.front( ).eye,
												  group.back( ).position,
												  group.front( ).time,
												  tracer_duration,
												  std::clamp( cfg.bullet_tracer_width.value, 0.5f, 6.0f ),
												  std::clamp( cfg.bullet_tracer_style.value, 0, 4 ),
												  t_seed,
												  tc.r, tc.g, tc.b, tc.a,
												  pawn } );
				}
				for ( const auto& impact : group )
				{
					if ( !overlay || time - impact.time > duration )
					{
						continue;
					}
					if ( m_bullet_impacts.size( ) == 64 )
					{
						m_bullet_impacts.erase( m_bullet_impacts.begin( ) );
					}
					m_bullet_impacts.push_back( impact );
				}
			}
			consumed = end;
		}
		m_buffered_impacts.erase( m_buffered_impacts.begin( ), m_buffered_impacts.begin( ) + consumed );
		std::erase_if( m_bullet_tracers, [ & ]( const bullet_tracer& tracer ) {
			return !cfg.bullet_tracers.value || tracer.local_pawn != pawn || tracer.time > time ||
				   time - tracer.time > tracer.duration;
		} );
		auto& glow = xdraw::get_glow( );
		for ( const auto& tracer : m_bullet_tracers )
		{
			const auto elapsed = time - tracer.time;
			const auto progress = std::clamp( elapsed / std::max( tracer.duration, 0.05f ), 0.0f, 1.0f );
			const auto fade = 1.0f - ( progress * progress );
			const auto alpha = static_cast<std::uint8_t>( static_cast<float>( tracer.a ) * fade );
			if ( alpha == 0 ) continue;
			const auto delta = tracer.end - tracer.start;
			const auto len = std::sqrt( delta.x * delta.x + delta.y * delta.y + delta.z * delta.z );
			if ( !std::isfinite( len ) || len < 1.0f ) continue;
			const auto dir = delta * ( 1.0f / len );
			const auto start_pos = tracer.start + dir * std::min( 14.0f, len * 0.2f );
			const auto col = xdraw::color{ tracer.r, tracer.g, tracer.b, alpha };
			const auto core_col = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( alpha * 0.92f ) };
			const auto glow_col = xdraw::color{ tracer.r, tracer.g, tracer.b, static_cast<std::uint8_t>( alpha * 0.65f ) };

			// Build orthonormal basis around ray for 3D lightning / effects
			const math::vector3 up_ref = std::abs( dir.z ) < 0.9f ? math::vector3{ 0, 0, 1 } : math::vector3{ 1, 0, 0 };
			const auto right = math::vector3{
				dir.y * up_ref.z - dir.z * up_ref.y,
				dir.z * up_ref.x - dir.x * up_ref.z,
				dir.x * up_ref.y - dir.y * up_ref.x }.normalized( );
			const auto up = math::vector3{
				right.y * dir.z - right.z * dir.y,
				right.z * dir.x - right.x * dir.z,
				right.x * dir.y - right.y * dir.x }.normalized( );

			if ( tracer.style == 1 ) // Photorealistic fractal branching lightning
			{
				const auto frame_flicker = static_cast<std::uint32_t>( elapsed * 24.0f );
				std::uint32_t rng = tracer.seed ^ ( frame_flicker * 0x9e3779b9u );
				const auto rand_s = [&]() {
					rng = rng * 1664525u + 1013904223u;
					return ( static_cast<float>( ( rng >> 8 ) & 0xffffu ) / 32767.5f ) - 1.0f;
				};
				constexpr int segs = 14;
				math::vector3 pts3d[ segs + 1 ]{};
				float pts2d[ ( segs + 1 ) * 2 ]{};
				int valid_pts = 0;
				const float amp = std::clamp( len * 0.032f, 3.0f, 18.0f );
				for ( int i = 0; i <= segs; ++i )
				{
					const float t_s = static_cast<float>( i ) / static_cast<float>( segs );
					const float env = std::sin( t_s * 3.14159265f );
					const float jx = ( i == 0 || i == segs ) ? 0.0f : rand_s( ) * amp * env;
					const float jy = ( i == 0 || i == segs ) ? 0.0f : rand_s( ) * amp * env;
					pts3d[ i ] = start_pos + ( tracer.end - start_pos ) * t_s + right * jx + up * jy;
					const auto proj = velocity::game::visual_camera.project( pts3d[ i ] );
					if ( velocity::game::camera_frame::projection_valid( proj ) )
					{
						pts2d[ valid_pts * 2 ] = proj.x;
						pts2d[ valid_pts * 2 + 1 ] = proj.y;
						++valid_pts;
					}
				}
				if ( valid_pts >= 2 )
				{
					glow.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, glow_col, false, tracer.width * 3.6f );
					draw_list.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, col, false, tracer.width * 1.4f );
					draw_list.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, core_col, false, std::max( 0.8f, tracer.width * 0.6f ) );
				}
				for ( int b = 0; b < 3; ++b )
				{
					const int idx = 3 + b * 3;
					if ( idx >= segs ) break;
					const auto origin_b = pts3d[ idx ];
					const auto b_dir = ( dir + right * ( rand_s( ) * 0.85f ) + up * ( rand_s( ) * 0.85f ) ).normalized( );
					const float b_len = std::clamp( len * 0.14f, 10.0f, 55.0f );
					const auto mid_b = origin_b + b_dir * ( b_len * 0.5f ) + right * ( rand_s( ) * 5.0f ) + up * ( rand_s( ) * 5.0f );
					const auto end_b = origin_b + b_dir * b_len;
					const auto p0 = velocity::game::visual_camera.project( origin_b );
					const auto p1 = velocity::game::visual_camera.project( mid_b );
					const auto p2 = velocity::game::visual_camera.project( end_b );
					if ( velocity::game::camera_frame::projection_valid( p0 ) &&
						 velocity::game::camera_frame::projection_valid( p1 ) &&
						 velocity::game::camera_frame::projection_valid( p2 ) )
					{
						const float bp[ 6 ]{ p0.x, p0.y, p1.x, p1.y, p2.x, p2.y };
						glow.polyline( { bp, 6 }, glow_col.alpha( static_cast<std::uint8_t>( alpha * 0.45f ) ), false, tracer.width * 2.0f );
						draw_list.polyline( { bp, 6 }, core_col.alpha( static_cast<std::uint8_t>( alpha * 0.7f ) ), false, std::max( 0.7f, tracer.width * 0.45f ) );
					}
				}
			}
			else if ( tracer.style == 2 ) // Double-Helix 3D Plasma Wave (amphs-style)
			{
				constexpr int segs = 28;
				const float radius = std::clamp( len * 0.014f, 2.2f, 8.5f ) * ( 0.4f + 0.6f * fade );
				const float turns = std::clamp( len / 95.0f, 2.0f, 8.0f );
				const float phase = elapsed * 14.0f;
				for ( int strand = 0; strand < 2; ++strand )
				{
					float pts2d[ ( segs + 1 ) * 2 ]{};
					int valid_pts = 0;
					const float offset_phase = strand == 0 ? 0.0f : 3.14159265f;
					for ( int i = 0; i <= segs; ++i )
					{
						const float t_s = static_cast<float>( i ) / static_cast<float>( segs );
						const float env = std::sin( t_s * 3.14159265f );
						const float ang = t_s * turns * 6.283185f - phase + offset_phase;
						const auto pos = start_pos + ( tracer.end - start_pos ) * t_s +
										 ( right * std::cos( ang ) + up * std::sin( ang ) ) * ( radius * env );
						const auto proj = velocity::game::visual_camera.project( pos );
						if ( velocity::game::camera_frame::projection_valid( proj ) )
						{
							pts2d[ valid_pts * 2 ] = proj.x;
							pts2d[ valid_pts * 2 + 1 ] = proj.y;
							++valid_pts;
						}
					}
					if ( valid_pts >= 2 )
					{
						glow.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, glow_col, false, tracer.width * 2.8f );
						draw_list.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, strand == 0 ? col : core_col, false, tracer.width * 1.1f );
					}
				}
			}
			else if ( tracer.style == 3 ) // Stardust / Glowing Pearls (amphs-style)
			{
				const int count = std::clamp( static_cast<int>( len / 26.0f ), 8, 36 );
				std::uint32_t rng = tracer.seed;
				const auto rand_f = [&]() {
					rng = rng * 1664525u + 1013904223u;
					return static_cast<float>( ( rng >> 8 ) & 0xffffu ) / 65535.0f;
				};
				for ( int i = 0; i < count; ++i )
				{
					const float t_s = ( static_cast<float>( i ) + 0.5f ) / static_cast<float>( count );
					const float drift = elapsed * 22.0f;
					const float jx = ( rand_f( ) - 0.5f ) * 10.0f;
					const float jy = ( rand_f( ) - 0.5f ) * 10.0f;
					const float twinkle = 0.5f + 0.5f * std::sin( elapsed * 18.0f + rand_f( ) * 6.283185f );
					const auto pos = start_pos + ( tracer.end - start_pos ) * t_s + right * jx + up * ( jy + drift * 0.35f );
					const auto p = velocity::game::visual_camera.project( pos );
					if ( !velocity::game::camera_frame::projection_valid( p ) ) continue;
					const float rad = std::max( 1.2f, tracer.width * ( 0.8f + 0.7f * twinkle ) );
					const auto pa = static_cast<std::uint8_t>( alpha * twinkle );
					glow.circle_filled( p.x, p.y, rad * 2.4f, glow_col.alpha( static_cast<std::uint8_t>( pa * 0.55f ) ) );
					draw_list.circle_filled( p.x, p.y, rad * 0.85f, core_col.alpha( pa ) );
					if ( ( i % 3 ) == 0 )
					{
						const float star_r = rad * 2.2f;
						draw_list.line( p.x - star_r, p.y, p.x + star_r, p.y, col.alpha( pa ), 1.0f );
						draw_list.line( p.x, p.y - star_r, p.x, p.y + star_r, col.alpha( pa ), 1.0f );
					}
				}
			}
			else if ( tracer.style == 4 ) // Flame / Plasma Fire Ribbon (amphs-style)
			{
				constexpr int segs = 20;
				float pts2d[ ( segs + 1 ) * 2 ]{};
				int valid_pts = 0;
				for ( int i = 0; i <= segs; ++i )
				{
					const float t_s = static_cast<float>( i ) / static_cast<float>( segs );
					const float env = std::sin( t_s * 3.14159265f );
					const float wave = std::sin( t_s * 18.0f - elapsed * 26.0f ) * 4.5f * env;
					const float rise = elapsed * 28.0f * env;
					const auto pos = start_pos + ( tracer.end - start_pos ) * t_s + right * wave + math::vector3{ 0, 0, rise };
					const auto proj = velocity::game::visual_camera.project( pos );
					if ( velocity::game::camera_frame::projection_valid( proj ) )
					{
						pts2d[ valid_pts * 2 ] = proj.x;
						pts2d[ valid_pts * 2 + 1 ] = proj.y;
						++valid_pts;
					}
				}
				if ( valid_pts >= 2 )
				{
					const auto fire_outer = xdraw::color{ 255, 95, 25, static_cast<std::uint8_t>( alpha * 0.72f ) };
					const auto fire_mid = xdraw::color{ 255, 185, 55, alpha };
					glow.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, fire_outer, false, tracer.width * 4.2f );
					draw_list.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, fire_mid, false, tracer.width * 1.8f );
					draw_list.polyline( { pts2d, static_cast<std::size_t>( valid_pts * 2 ) }, core_col, false, std::max( 0.8f, tracer.width * 0.7f ) );
				}
			}
			else // Style 0: Beam
			{
				const auto p0 = velocity::game::visual_camera.project( start_pos );
				const auto p1 = velocity::game::visual_camera.project( tracer.end );
				if ( velocity::game::camera_frame::projection_valid( p0 ) &&
					 velocity::game::camera_frame::projection_valid( p1 ) )
				{
					const float line[ 4 ]{ p0.x, p0.y, p1.x, p1.y };
					glow.polyline( { line, 4 }, glow_col, false, tracer.width * 2.6f );
					draw_list.polyline( { line, 4 }, col, false, tracer.width );
					draw_list.polyline( { line, 4 }, core_col.alpha( static_cast<std::uint8_t>( alpha * 0.75f ) ), false, std::max( 0.7f, tracer.width * 0.45f ) );
				}
			}
		}

		// Render configurable 3D bullet spark particles
		std::erase_if( m_bullet_sparks, [ & ]( const bullet_spark_burst& sb ) {
			return !sparks || sb.local_pawn != pawn || sb.time > time || time - sb.time > sb.duration;
		} );
		for ( const auto& sb : m_bullet_sparks )
		{
			const float elapsed = time - sb.time;
			const float progress = std::clamp( elapsed / std::max( sb.duration, 0.05f ), 0.0f, 1.0f );
			const float fade = 1.0f - ( progress * progress );
			const auto alpha = static_cast<std::uint8_t>( static_cast<float>( sb.a ) * fade );
			if ( alpha == 0 ) continue;
			const auto col = xdraw::color{ sb.r, sb.g, sb.b, alpha };
			const auto core = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( alpha * 0.9f ) };
			const auto gcol = xdraw::color{ sb.r, sb.g, sb.b, static_cast<std::uint8_t>( alpha * 0.6f ) };

			std::uint32_t rng = sb.seed;
			const auto rand_f = [&]() {
				rng = rng * 1664525u + 1013904223u;
				return static_cast<float>( ( rng >> 8 ) & 0xffffu ) / 65535.0f;
			};

			if ( sb.style == 2 ) // Double Shockwave ring + core burst
			{
				const auto center_p = velocity::game::visual_camera.project( sb.position );
				if ( velocity::game::camera_frame::projection_valid( center_p ) )
				{
					const float ease = 1.0f - std::pow( 1.0f - progress, 2.5f );
					const float radius = ( 4.0f + 28.0f * ease ) * sb.size;
					glow.circle( center_p.x, center_p.y, radius, gcol, 28, 3.6f );
					draw_list.circle( center_p.x, center_p.y, radius, col, 28, 1.5f );
					// Secondary trailing inner ring
					if ( progress > 0.12f )
					{
						const float r2 = radius * 0.62f;
						draw_list.circle( center_p.x, center_p.y, r2, core.alpha( static_cast<std::uint8_t>( alpha * 0.65f ) ), 24, 1.0f );
					}
					if ( progress < 0.32f )
					{
						const float fp = 1.0f - ( progress / 0.32f );
						glow.circle_filled( center_p.x, center_p.y, radius * 0.45f * fp + 2.0f, gcol );
						draw_list.circle_filled( center_p.x, center_p.y, radius * 0.22f * fp + 1.0f, core );
					}
				}
			}
			else
			{
				for ( int k = 0; k < sb.count; ++k )
				{
					const float theta = rand_f( ) * 6.283185f;
					const float phi = ( rand_f( ) - 0.3f ) * 2.2f;
					const float spd = ( 22.0f + rand_f( ) * 55.0f ) * sb.size;
					const math::vector3 vel{
						std::cos( theta ) * std::cos( phi ) * spd,
						std::sin( theta ) * std::cos( phi ) * spd,
						std::sin( phi ) * spd + 18.0f
					};
					const auto pos = sb.position + vel * elapsed + math::vector3{ 0, 0, -105.0f * elapsed * elapsed };
					const auto p_now = velocity::game::visual_camera.project( pos );
					if ( !velocity::game::camera_frame::projection_valid( p_now ) ) continue;

					if ( sb.style == 1 ) // 8-point Star flare + bokeh glow
					{
						const float r = ( 3.0f + 2.6f * fade ) * sb.size;
						const float dr = r * 0.62f;
						glow.circle_filled( p_now.x, p_now.y, r * 1.15f, gcol );
						draw_list.line( p_now.x - r, p_now.y, p_now.x + r, p_now.y, col, 1.35f );
						draw_list.line( p_now.x, p_now.y - r, p_now.x, p_now.y + r, col, 1.35f );
						draw_list.line( p_now.x - dr, p_now.y - dr, p_now.x + dr, p_now.y + dr, core, 0.9f );
						draw_list.line( p_now.x - dr, p_now.y + dr, p_now.x + dr, p_now.y - dr, core, 0.9f );
						draw_list.circle_filled( p_now.x, p_now.y, std::max( 1.0f, r * 0.25f ), core );
					}
					else if ( sb.style == 3 ) // Crackling multi-segment Electric arcs
					{
						const auto p0 = velocity::game::visual_camera.project( sb.position );
						if ( velocity::game::camera_frame::projection_valid( p0 ) )
						{
							const float j = 11.0f * sb.size;
							const float m1x = p0.x + ( p_now.x - p0.x ) * 0.35f + ( rand_f( ) - 0.5f ) * j;
							const float m1y = p0.y + ( p_now.y - p0.y ) * 0.35f + ( rand_f( ) - 0.5f ) * j;
							const float m2x = p0.x + ( p_now.x - p0.x ) * 0.70f + ( rand_f( ) - 0.5f ) * j;
							const float m2y = p0.y + ( p_now.y - p0.y ) * 0.70f + ( rand_f( ) - 0.5f ) * j;
							const float arc[ 8 ]{ p0.x, p0.y, m1x, m1y, m2x, m2y, p_now.x, p_now.y };
							glow.polyline( { arc, 8 }, gcol, false, 3.2f );
							draw_list.polyline( { arc, 8 }, col, false, 1.6f );
							draw_list.polyline( { arc, 8 }, core, false, 0.85f );
						}
					}
					else // Rich Glowing Ember Streaks (style 0)
					{
						const float prev_t = std::max( 0.0f, elapsed - 0.055f );
						const auto prev_pos = sb.position + vel * prev_t + math::vector3{ 0, 0, -105.0f * prev_t * prev_t };
						const auto p_prev = velocity::game::visual_camera.project( prev_pos );
						if ( velocity::game::camera_frame::projection_valid( p_prev ) )
						{
							const float seg[ 4 ]{ p_prev.x, p_prev.y, p_now.x, p_now.y };
							glow.polyline( { seg, 4 }, gcol, false, 3.0f * sb.size * 0.8f );
							draw_list.polyline( { seg, 4 }, col, false, std::max( 1.2f, sb.size * 0.9f ) );
							draw_list.circle_filled( p_now.x, p_now.y, std::max( 1.1f, sb.size * 0.7f ), core );
						}
					}
				}
			}
		}
		if ( !overlay )
		{
			m_bullet_impacts.clear( );
			return;
		}
		constexpr auto base_half_size{ 2.15f };

		for ( auto it = this->m_bullet_impacts.begin( ); it != this->m_bullet_impacts.end( ); )
		{
			const auto elapsed = time - it->time;
			const auto progress = std::clamp( elapsed / std::max( duration, 0.05f ), 0.0f, 1.0f );
			const auto fade = 1.0f - ( progress * progress );
			const auto alpha = static_cast<std::uint8_t>( fade * 255.0f );

			if ( alpha == 0 )
			{
				++it;
				continue;
			}

			// Smooth pop-in scale + gentle 3D rotation
			const float pop = std::min( elapsed / 0.09f, 1.0f );
			const float ease_pop = 1.0f - std::pow( 1.0f - pop, 3.0f );
			const float half_size = base_half_size * ( 0.35f + 0.65f * ease_pop ) * ( 1.0f - 0.15f * progress );
			const float yaw = elapsed * 1.35f + static_cast<float>( it->order ) * 0.7f;
			const float cy = std::cos( yaw ), sy_r = std::sin( yaw );

			const auto rot_offset = [ & ]( float x, float y, float z ) -> math::vector3 {
				return it->position + math::vector3{ x * cy - y * sy_r, x * sy_r + y * cy, z };
			};

			const math::vector3 corners[ 8 ]{
				rot_offset( -half_size, -half_size, -half_size ),
				rot_offset( half_size, -half_size, -half_size ),
				rot_offset( half_size, half_size, -half_size ),
				rot_offset( -half_size, half_size, -half_size ),
				rot_offset( -half_size, -half_size, half_size ),
				rot_offset( half_size, -half_size, half_size ),
				rot_offset( half_size, half_size, half_size ),
				rot_offset( -half_size, half_size, half_size ),
			};

			float sx[ 8 ]{ }, sy[ 8 ]{ };
			auto all_valid{ true };

			for ( auto i = 0; i < 8; ++i )
			{
				const auto proj = velocity::game::visual_camera.project( corners[ i ] );
				if ( !velocity::game::camera_frame::projection_valid( proj ) )
				{
					all_valid = false;
					break;
				}

				sx[ i ] = proj.x;
				sy[ i ] = proj.y;
			}

			if ( !all_valid )
			{
				++it;
				continue;
			}

			const auto scale_alpha = [ alpha ]( xdraw::color c ) -> xdraw::color {
				return xdraw::color{ c.r, c.g, c.b,
									 static_cast<std::uint8_t>( ( c.a / 255.0f ) * ( alpha / 255.0f ) * 255.0f ) };
			};
			const auto fill_col = scale_alpha( cfg.bullet_impact_effect_fill_color.value );
			const auto edge_col = scale_alpha( cfg.bullet_impact_effect_edge_color.value );

			// Expanding neon shockwave ring & white-hot impact flash in first 0.35s
			const auto center_proj = velocity::game::visual_camera.project( it->position );
			if ( velocity::game::camera_frame::projection_valid( center_proj ) )
			{
				if ( elapsed < 0.35f )
				{
					const float rp = elapsed / 0.35f;
					const float ring_fade = 1.0f - rp * rp;
					const float dist = std::max( 60.0f, ( it->position - velocity::game::visual_camera.origin ).length( ) );
					const float ring_r = ( 3.0f + 22.0f * ( 1.0f - std::pow( 1.0f - rp, 2.5f ) ) ) * std::clamp( 380.0f / dist, 0.35f, 1.8f );
					const auto ring_a = static_cast<std::uint8_t>( 210.0f * ring_fade );
					glow.circle( center_proj.x, center_proj.y, ring_r, xdraw::color{ edge_col.r, edge_col.g, edge_col.b, static_cast<std::uint8_t>( ring_a * 0.65f ) }, 24, 3.0f );
					draw_list.circle( center_proj.x, center_proj.y, ring_r, xdraw::color{ edge_col.r, edge_col.g, edge_col.b, ring_a }, 24, 1.35f );
				}
				if ( elapsed < 0.14f )
				{
					const float fp = 1.0f - ( elapsed / 0.14f );
					const auto fa = static_cast<std::uint8_t>( 235.0f * fp * fp );
					glow.circle_filled( center_proj.x, center_proj.y, 6.5f * fp + 2.0f, xdraw::color{ edge_col.r, edge_col.g, edge_col.b, static_cast<std::uint8_t>( fa * 0.6f ) } );
					draw_list.circle_filled( center_proj.x, center_proj.y, 2.8f * fp + 0.8f, xdraw::color{ 255, 255, 255, fa } );
				}
			}

			constexpr int faces[ 6 ][ 4 ]{
				{ 0, 3, 2, 1 }, { 4, 5, 6, 7 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 4, 7, 3 }, { 1, 2, 6, 5 },
			};

			for ( const auto& f : faces )
			{
				float poly[ 8 ]{
					sx[ f[ 0 ] ], sy[ f[ 0 ] ], sx[ f[ 1 ] ], sy[ f[ 1 ] ],
					sx[ f[ 2 ] ], sy[ f[ 2 ] ], sx[ f[ 3 ] ], sy[ f[ 3 ] ],
				};

				draw_list.convex_filled( { poly, 8 }, fill_col );
			}

			constexpr std::pair<int, int> edges[ 12 ]{
				{ 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 }, { 4, 5 }, { 5, 6 },
				{ 6, 7 }, { 7, 4 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 },
			};

			if ( cfg.bullet_impact_effect_glow )
			{
				const auto strength = std::isfinite( cfg.bullet_impact_effect_glow_strength.value )
										  ? std::clamp( cfg.bullet_impact_effect_glow_strength.value, 0.f, 4.f )
										  : 1.f;

				const auto edge_glow_a =
					static_cast<std::uint8_t>( std::clamp( static_cast<float>( edge_col.a ) * strength * 0.85f, 0.f, 255.f ) );
				const auto edge_glow_col = xdraw::color{ edge_col.r, edge_col.g, edge_col.b, edge_glow_a };

				const auto fill_glow_a =
					static_cast<std::uint8_t>( std::clamp( static_cast<float>( fill_col.a ) * strength * 0.65f, 0.f, 255.f ) );
				const auto fill_glow_col = xdraw::color{ fill_col.r, fill_col.g, fill_col.b, fill_glow_a };

				for ( const auto& f : faces )
				{
					float poly[ 8 ]{
						sx[ f[ 0 ] ], sy[ f[ 0 ] ], sx[ f[ 1 ] ], sy[ f[ 1 ] ],
						sx[ f[ 2 ] ], sy[ f[ 2 ] ], sx[ f[ 3 ] ], sy[ f[ 3 ] ],
					};

					glow.convex_filled( { poly, 8 }, fill_glow_col );
				}

				for ( const auto& [ a, b ] : edges )
				{
					const float line[ 4 ]{ sx[ a ], sy[ a ], sx[ b ], sy[ b ] };
					glow.polyline( { line, 4 }, edge_glow_col, false, 2.8f );
				}
			}

			for ( const auto& [ a, b ] : edges )
			{
				const float line[ 4 ]{ sx[ a ], sy[ a ], sx[ b ], sy[ b ] };
				draw_list.polyline( { line, 4 }, edge_col, false, 1.3f );
			}

			++it;
		}
	}

} // namespace features::misc
