// ================================================================================
// Misc menu tab
// ================================================================================

#include <pch/platform.hpp>
#include <core/settings.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/features/misc/other.hpp>
#include <map>
#include <core/rendering/rendering.hpp>

namespace rendering {

	namespace detail {

		constexpr const char* sound_types[]{ "shop click",	"home click", "bell",	"killcard",	 "bullet casing",
											 "coin pickup", "item drop",  "popcan", "key press", "custom", "Koch", "Brataaan",
											 "Голда" };
		constexpr auto k_sound_type_count{ static_cast<int>( std::size( sound_types ) ) };

		static_assert( k_sound_type_count == int( settings::misc::impacts::sound_type::thunder ) );

		void draw_custom_sound_picker( config::str& file_setting, std::string_view label, std::string_view preview, float volume )
		{
			using features::misc::impacts;
			struct picker_state {
				std::vector<std::string> files;
				std::string value;
				int selected{ -1 };
				bool initialized{ };
			};
			static std::map<std::string, picker_state, std::less<>> pickers;
			auto& picker = pickers[ std::string( label ) ];
			if ( !picker.initialized )
			{
				picker.files = impacts::list_custom_sounds( );
				picker.initialized = true;
			}
			if ( picker.value != file_setting.value )
			{
				picker.value = file_setting.value;
				const auto found = std::find( picker.files.begin( ), picker.files.end( ), file_setting.value );
				picker.selected = found == picker.files.end( ) ? -1 : static_cast<int>( found - picker.files.begin( ) );
			}

			std::vector<const char*> names;
			names.reserve( picker.files.size( ) );
			for ( const auto& file : picker.files )
			{
				names.push_back( file.c_str( ) );
			}
			if ( xui::combo( label, picker.selected, names.data( ), static_cast<int>( names.size( ) ) ) &&
				 picker.selected >= 0 && picker.selected < static_cast<int>( picker.files.size( ) ) )
			{
				file_setting.value = picker.files[ picker.selected ];
				picker.value = file_setting.value;
			}

			const auto playable = picker.selected >= 0 && impacts::prepare_custom_sound( file_setting.value );
			const auto button_width = std::max( 1.f, ( xui::layout::avail( ).first - 22.f - 2.f * xui::ctx( ).style.item_spacing_x ) * 0.5f );
			if ( xui::button( preview, button_width, 22.f ) && playable )
			{
				( void )impacts::play_sound( int( settings::misc::impacts::sound_type::custom ), volume, file_setting.value );
			}
			xui::layout::same_line( );
			if ( xui::button( std::string( "refresh##" ) + std::string( label ), button_width, 22.f ) )
			{
				impacts::refresh_custom_sounds( );
				for ( auto& [ key, state ] : pickers )
				{
					state = { };
				}
			}
			xui::layout::same_line( );
			const auto icon = xui::layout::item( 22.f, 22.f );
			const auto* window = xui::layout::current_window_const( );
			const auto& input = xui::ctx( ).input;
			const bool hovered = window && input.in_rect( window->bounds ) && input.in_rect( icon ) && !xui::ctx( ).overlay_blocking( );
			const auto& style = xui::ctx( ).style;
			auto& draw = xui::draw::current( );
			const auto color = hovered ? style.accent : style.text_dim;
			draw.circle( icon.x + icon.w * .5f, icon.y + icon.h * .5f, 7.f, color );
			const auto [ iw, ih ] = xdraw::measure_text( "i" );
			draw.text( icon.x + ( icon.w - iw ) * .5f, icon.y + ( icon.h - ih ) * .5f, "i", color );
			if ( hovered )
			{
				const auto path = impacts::custom_sounds_directory( ).string( );
				if ( input.mouse_clicked )
				{
					xui::ctx( ).widget_clicked = true;
					xui::ctx( ).active_window = xui::null_id;
					if ( !path.empty( ) )
					{
						( void )SDL_SetClipboardText( path.c_str( ) );
					}
				}

				const auto title = path.empty( ) ? "sounds folder unavailable" : "sounds folder";
				const auto screen_w = xdraw::viewport_size( ).first;
				const float max_width = std::max( 1.f, std::min( 520.f, float( screen_w ) - 32.f ) );
				std::vector<std::string> lines( 1 );
				for ( std::size_t i = 0; i < path.size( ); )
				{
					std::size_t end = i + 1;
					while ( end < path.size( ) && ( static_cast<unsigned char>( path[ end ] ) & 0xc0 ) == 0x80 ) ++end;
					const auto character = path.substr( i, end - i );
					if ( !lines.back( ).empty( ) && xdraw::measure_text( lines.back( ) + character ).first > max_width ) lines.emplace_back( );
					lines.back( ) += character;
					i = end;
				}
				float width = xdraw::measure_text( title ).first;
				for ( const auto& line : lines ) width = std::max( width, xdraw::measure_text( line ).first );
				const float line_height = std::max( 1.f, xdraw::measure_text( "Ag" ).second );
				const float box_w = width + 20.f, box_h = ( lines.size( ) + 1.f ) * line_height + 18.f;
				const auto box = xui::layout::popup_bounds( icon, box_w, box_h, 6.0f );
				auto background = style.popup_bg;
				background.a = 245;
				draw.push_clip_absolute( box.x, box.y, box.w, box.h );
				xui::draw::themed_panel( draw, box.x, box.y, box.w, box.h, background, style.accent, style, 0.65f, false, 0 );
				draw.text( box.x + 10.f, box.y + 8.f, title, style.accent );
				for ( std::size_t i = 0; i < lines.size( ); ++i )
				{
					draw.text( box.x + 10.f, box.y + 8.f + ( i + 1.f ) * line_height, lines[ i ], style.text );
				}
				draw.pop_clip( );
			}
		}

		constexpr const char* marker_types[]{ "classic", "damage", "both" };
		constexpr const char* impact_types[]{ "overlay", "sparks", "both" };
		constexpr const char* death_fx_styles[]{ "particle burst", "lightning strike", "shockwave nova", "soul ascension", "shatter explosion" };
		constexpr const char* scope_styles[]{ "crosshair lines", "gradient lines", "dual color", "tactical ticks", "neon brackets" };

		constexpr const char* primary_weapons[]{ "none", "rifle", "scoped rifle", "scout", "awp", "auto sniper" };
		constexpr const char* secondary_weapons[]{ "none", "dual elites", "five-seven/tec-9", "deagle", "revolver" };
		constexpr const char* grenade_names[]{ "molotov", "he grenade", "smoke", "flashbang", "decoy" };

		constexpr const char* hat_types[]{ "classic", "lotus", "origami", "eclipse" };

	} // namespace detail

	void menu::draw_misc( float group_w ) const
	{
		auto& m = settings::g_misc;

		const auto wx = this->m_x;
		const auto wy = this->m_y;
		const auto content_x = this->m_body_x;
		const auto body_y = this->m_body_y;
		const auto content_w = this->m_body_w;
		const auto col_w = ( content_w - tokens::gap ) * 0.5f;
		const auto right_x = content_x + col_w + tokens::gap;

		const auto subtab = this->m_subtab;

		xui::layout::set_cursor( content_x - wx, body_y - wy );

		// Subtab 0: Main (General + Movement)
		if ( subtab == 0 )
		{
			auto& mov = settings::g_movement;
			auto& ab = m.m_autobuy;

			if ( xui::begin_child( "##misc_general", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "radar reveal", m.reveal_radar );
				xui::checkbox( "scoreboard weapons", m.m_scoreboard_weapons.enabled );
				xui::checkbox( "preserve killfeed", m.preserve_killfeed );
				if ( xui::begin_popup( "##killfeed_popup", 240.0f ) )
				{
					xui::checkbox( "auto clear after round end", m.killfeed_auto_clear_round_end );
					if ( xui::button( "clear killfeed", 150.f, 22.f ) ) features::misc::other::clear_killfeed( );
					xui::end_popup( );
				}

				xui::checkbox( "auto buy", ab.enabled );
				if ( xui::begin_popup( "##autobuy_popup", 220.0f ) )
				{
					xui::combo( "primary##ab", ab.primary_weapon, detail::primary_weapons, 6 );
					xui::combo( "secondary##ab", ab.secondary_weapon, detail::secondary_weapons, 5 );
					xui::checkbox( "armor##ab", ab.armor );
					xui::checkbox( "defuser##ab", ab.defuser );
					xui::checkbox( "taser##ab", ab.taser );
					xui::multicombo( "grenades##ab", ab.grenades, detail::grenade_names, 5 );
					xui::end_popup( );
				}

				xui::layout::separator( );
				xui::checkbox( "clan tag spammer", m.m_name_changer.clantag );
				if ( xui::begin_popup( "##clantag_popup", 230.0f ) )
				{
					static constexpr const char* clantag_anims[]{
						"static", "typewriter", "marquee", "glitch", "wave case", "bounce"
					};
					xui::text_input( "text##ct", m.m_name_changer.clantag_text.value, 24, "velocity" );
					xui::combo( "animation##ct", m.m_name_changer.clantag_anim.value, clantag_anims, 6 );
					xui::slider_float( "speed##ct", m.m_name_changer.clantag_speed, 0.25f, 3.0f, "%.2fx" );
					xui::checkbox( "brackets [tag]##ct", m.m_name_changer.clantag_brackets );
					xui::end_popup( );
				}
				xui::checkbox( "name override", m.m_name_changer.override_name );
				if ( xui::begin_popup( "##override_name_popup", 220.0f ) )
				{
					xui::text_input( "name##nc", m.m_name_changer.name.value, 32, "player name..." );
					xui::end_popup( );
				}

				xui::checkbox( "china hat", m.m_hud.m_hat.enabled );
				if ( xui::begin_popup( "##hat_popup", 230.f ) )
				{
					xui::combo( "style##hat", m.m_hud.m_hat.type.value, detail::hat_types, std::size( detail::hat_types ) );
					xui::color_picker( "color##hat", m.m_hud.m_hat.color );
					xui::color_picker( "secondary color##hat", m.m_hud.m_hat.secondary_color );
					xui::checkbox( "glow##hat", m.m_hud.m_hat.glow );
					if ( m.m_hud.m_hat.glow.value )
						xui::slider_float( "glow strength##hat", m.m_hud.m_hat.glow_strength, 0.1f, 1.0f, "%.2f" );
					xui::end_popup( );
				}

				xui::layout::separator( );
				xui::checkbox( "fps boost (multithread)", m.m_fps_boost.enabled );
				if ( xui::begin_popup( "##fpsboost_popup", 230.0f ) )
				{
					xui::checkbox( "pin threads to cores", m.m_fps_boost.pin_threads );
					xui::checkbox( "physical p-cores / ccd", m.m_fps_boost.p_cores_only );
					xui::checkbox( "low timer slack (1ns)", m.m_fps_boost.low_timer_slack );
					xui::checkbox( "boost thread priority", m.m_fps_boost.boost_priority );
					xui::end_popup( );
				}

				xui::checkbox( "disable console spam", m.disable_game_logs );

				xui::end_child( );
			}

			xui::layout::set_cursor( right_x - wx, body_y - wy );

			if ( xui::begin_child( "##misc_movement", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "bunny hop", mov.bhop );

				xui::checkbox( "auto strafe", mov.airstrafe );
				if ( xui::begin_popup( "##autostrafe_popup", 240.0f ) )
				{
					xui::checkbox( "fully directional##strafe", mov.airstrafe_fully_directional );
					xui::slider_float( "smoothness##strafe", mov.airstrafe_smoothness, 0.0f, 100.0f, "%.0f%%" );
					xui::checkbox( "slide on ramp##strafe", mov.airstrafe_ramp_slide );
					if ( mov.airstrafe_ramp_slide.value )
					{
						xui::slider_float( "ramp strength##strafe", mov.airstrafe_ramp_strength, 10.0f, 100.0f, "%.0f%%" );
					}
					xui::end_popup( );
				}

				xui::checkbox( "quick stop", mov.fast_stop );
				xui::checkbox( "slow walk", mov.slowwalk );
				if ( xui::begin_popup( "##slowwalk_popup", 220.0f ) )
				{
					xui::slider_float( "speed", mov.slowwalk_speed, 1.0f, 100.0f, "%.0f%%" );
					xui::end_popup( );
				}

				xui::checkbox( "edge jump", mov.edgejump );
				xui::checkbox( "edge stop", mov.edgestop );
				xui::checkbox( "edge bug", mov.edgebug );
				if ( xui::begin_popup( "##edgebug_popup", 250.0f ) )
				{
					xui::checkbox( "auto steer##eb", mov.edgebug_steer );
					if ( mov.edgebug_steer.value )
					{
						xui::slider_float( "steer fov##eb", mov.edgebug_fov, 15.0f, 180.0f, "%.0f deg" );
						xui::slider_int( "search ticks##eb", mov.edgebug_ticks, 8, 64, "%d" );
						xui::slider_int( "lock ticks##eb", mov.edgebug_lock_ticks, 1, 32, "%d" );
						xui::checkbox( "yaw assist##eb", mov.edgebug_yaw_assist );
					}
					else
					{
						static const char* edgebug_modes[] = { "0: loose", "1: edge trace (default)", "2: no jump held",
															   "3: min speed", "4: strict vz" };
						xui::combo( "mode##eb", mov.edgebug_mode.value, edgebug_modes, 5 );
						xui::slider_int( "passes##eb", mov.edgebug_passes, 1, 5, "%d" );
						xui::checkbox( "jump steps##eb", mov.edgebug_include_jump_steps );
					}
					xui::end_popup( );
				}
				xui::checkbox( "jump bug", mov.jumpbug );
				xui::checkbox( "pixel surf", mov.pixel_surf );
				if ( xui::begin_popup( "##pixelsurf_popup", 220.0f ) )
				{
					xui::checkbox( "3d edge line##ps", mov.pixel_surf_visual );
					xui::end_popup( );
				}
				xui::checkbox( "texture bug", mov.texturebug );
				xui::checkbox( "rise bug", mov.risebug );
				xui::checkbox( "head surf", mov.head_surf );
				xui::checkbox( "fast ladder", mov.fastladder );
				xui::checkbox( "fireman", mov.fireman );
				xui::checkbox( "slide walk", mov.slidewalk );
				xui::layout::separator( );
				xui::checkbox( "movement trail", mov.m_player_trail.enabled );
				if ( xui::begin_popup( "##trail_popup", 220.0f ) )
				{
					xui::color_picker( "color##trail", mov.m_player_trail.color );
					xui::slider_float( "duration##trail", mov.m_player_trail.duration, 0.3f, 4.0f, "%.2fs" );
					xui::slider_float( "width##trail", mov.m_player_trail.width, 0.8f, 6.0f, "%.1fpx" );
					xui::end_popup( );
				}
				xui::checkbox( "movement feedback", mov.m_feedback.chat_log );
				if ( xui::begin_popup( "##mov_fb_popup", 250.0f ) )
				{
					xui::checkbox( "chat logs##mfb", mov.m_feedback.chat_log );
					xui::checkbox( "hit sounds##mfb", mov.m_feedback.sound );
					if ( mov.m_feedback.sound.value )
					{
						static const char* mfb_sounds[] = { "none", "bell", "cod", "skeet", "flick", "click", "bubble", "thunder" };
						xui::combo( "sound##mfb", mov.m_feedback.sound_type.value, mfb_sounds, 8 );
						xui::slider_float( "volume##mfb", mov.m_feedback.sound_volume, 0.05f, 1.0f, "%.0f%%" );
					}
					xui::checkbox( "screen effects##mfb", mov.m_feedback.screen_effect );
					if ( mov.m_feedback.screen_effect.value )
					{
						xui::color_picker( "effect color##mfb", mov.m_feedback.effect_color );
						xui::slider_float( "duration##mfb", mov.m_feedback.effect_duration, 0.15f, 1.5f, "%.2fs" );
					}
					xui::layout::separator( );
					xui::checkbox( "edgebug##mfb", mov.m_feedback.track_edgebug );
					xui::checkbox( "pixel surf##mfb", mov.m_feedback.track_pixelsurf );
					xui::checkbox( "bhop & jumpbug##mfb", mov.m_feedback.track_bhop );
					xui::checkbox( "texture/rise/head##mfb", mov.m_feedback.track_wall_tech );
					xui::end_popup( );
				}
				xui::checkbox( "movement helper", mov.m_helper.enabled );
				if ( xui::begin_popup( "##mov_helper_popup", 240.0f ) )
				{
					xui::checkbox( "pixel surf lines##mh", mov.m_helper.show_pixelsurf );
					xui::checkbox( "edgebug lines##mh", mov.m_helper.show_edgebug );
					xui::checkbox( "head surf lines##mh", mov.m_helper.show_headsurf );
					xui::checkbox( "texture/rise lines##mh", mov.m_helper.show_walltech );
					xui::checkbox( "spot tags##mh", mov.m_helper.show_labels );
					xui::slider_float( "scan range##mh", mov.m_helper.range, 150.0f, 500.0f, "%.0f u" );
					xui::slider_float( "line width##mh", mov.m_helper.line_width, 0.8f, 3.0f, "%.1fpx" );
					xui::end_popup( );
				}
				xui::end_child( );
			}
		}

		// Subtab 1: Feedback and logs
		if ( subtab == 1 )
		{
			auto& impacts = m.m_impacts;
			auto& traj = m.m_projectile_trajectory;
			auto& dlights = m.m_dlight;
			auto& pen = settings::g_combat.m_penetration_crosshair;

			if ( xui::begin_child( "##misc_hit_kill", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "hit sound", impacts.hit_sound );
				if ( xui::begin_popup( "##hitsound_popup", 220.0f ) )
				{
					xui::combo( "type##hs", impacts.hit_sound_type.value, detail::sound_types,
								detail::k_sound_type_count );
					xui::slider_float( "volume##hs", impacts.hit_sound_volume, 1.0f, 100.0f, "%.0f%%" );
					if ( impacts.hit_sound_type.value == settings::misc::impacts::sound_type::custom )
					{
						detail::draw_custom_sound_picker( impacts.custom_hit_sound, "sound##hs", "preview##hs",
														  impacts.hit_sound_volume.value );
					}
					else if ( xui::button( "preview##hs", xui::layout::avail( ).first, 22.f ) )
					{
						( void )features::misc::impacts::play_sound( int( impacts.hit_sound_type.value ),
							impacts.hit_sound_volume.value, { } );
					}
					xui::end_popup( );
				}

				xui::checkbox( "kill sound", impacts.death_sound );
				if ( xui::begin_popup( "##deathsound_popup", 220.0f ) )
				{
					xui::combo( "type##ds", impacts.death_sound_type.value, detail::sound_types,
								detail::k_sound_type_count );
					xui::slider_float( "volume##ds", impacts.death_sound_volume, 1.0f, 100.0f, "%.0f%%" );
					if ( impacts.death_sound_type.value == settings::misc::impacts::sound_type::custom )
					{
						detail::draw_custom_sound_picker( impacts.custom_death_sound, "sound##ds", "preview##ds",
														  impacts.death_sound_volume.value );
					}
					else if ( xui::button( "preview##ds", xui::layout::avail( ).first, 22.f ) )
					{
						( void )features::misc::impacts::play_sound( int( impacts.death_sound_type.value ),
							impacts.death_sound_volume.value, { } );
					}
					xui::end_popup( );
				}

				xui::checkbox( "hit marker", impacts.hit_marker );
				if ( xui::begin_popup( "##hitmarker_popup", 220.0f ) )
				{
					xui::combo( "type##hm", impacts.hit_marker_type.value, detail::marker_types, 3 );
					xui::slider_float( "duration##hm", impacts.hit_marker_duration, 0.1f, 5.0f, "%.1fs" );
					xui::color_picker( "color##hm", impacts.hit_marker_color );
					xui::end_popup( );
				}

				xui::checkbox( "hit screen flash", impacts.hit_effect );
				if ( xui::begin_popup( "##hitfx_popup", 220.0f ) )
				{
					xui::color_picker( "color##hitfx", impacts.hit_effect_color );
					xui::slider_float( "duration##hitfx", impacts.hit_effect_duration, 0.1f, 5.0f, "%.1fs" );
					xui::slider_float( "strength##hitfx", impacts.hit_effect_strength, 1.0f, 100.0f, "%.0f%%" );
					xui::end_popup( );
				}

				xui::checkbox( "kill effect", impacts.death_effect );
				if ( xui::begin_popup( "##deathfx_popup", 225.0f ) )
				{
					xui::combo( "style##deathfx", impacts.death_effect_style.value, detail::death_fx_styles, 5 );
					xui::color_picker( "color##deathfx", impacts.death_effect_color );
					if ( impacts.death_effect_style.value == 1 )
					{
						xui::checkbox( "hide floor ring", impacts.hide_ring );
						if ( !impacts.hide_ring.value )
							xui::slider_float( "ring radius", impacts.ring_radius, 18.f, 110.f, "%.0f" );
						xui::checkbox( "mute thunder", impacts.mute_thunder );
						if ( !impacts.mute_thunder.value )
						{
							xui::slider_float( "thunder volume", impacts.thunder_volume, 1.f, 100.f, "%.0f%%" );
							if ( xui::button( "preview thunder", xui::layout::avail( ).first, 22.f ) )
							{
								( void )features::misc::impacts::play_sound( int( settings::misc::impacts::sound_type::thunder ),
									impacts.thunder_volume.value, { } );
							}
						}
					}
					xui::end_popup( );
				}

				xui::end_child( );
			}

			xui::layout::set_cursor( right_x - wx, body_y - wy );

			if ( xui::begin_child( "##misc_logs", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "hit logs", impacts.hit_log );
				if ( xui::begin_popup( "##hitlog_popup", 220.0f ) )
				{
					xui::slider_float( "duration##hl", impacts.hit_log_duration, 0.5f, 10.0f, "%.1fs" );
					xui::end_popup( );
				}

				xui::checkbox( "miss logs", impacts.miss_log );
				if ( xui::begin_popup( "##misslog_popup", 220.0f ) )
				{
					xui::slider_float( "duration##ml", impacts.miss_log_duration, 0.5f, 10.0f, "%.1fs" );
					xui::end_popup( );
				}

				xui::checkbox( "console logs", impacts.console_log );
				xui::checkbox( "chat logs", impacts.chat_log );
				xui::layout::separator( );

				xui::checkbox( "grenade prediction", traj.enabled );
				if ( xui::begin_popup( "##traj_popup", 220.0f ) )
				{
					xui::checkbox( "straight throw", traj.straight_throw );
					xui::color_picker( "held color", traj.held_color );
					xui::color_picker( "thrown color", traj.thrown_color );
					xui::color_picker( "will damage held color", traj.will_deal_damage_held_color );
					xui::color_picker( "will damage thrown color", traj.will_deal_damage_thrown_color );
					xui::end_popup( );
				}

				xui::checkbox( "penetration crosshair", pen.enabled );
				if ( xui::begin_popup( "##pen_popup", 220.0f ) )
				{
					xui::checkbox( "glow##pen", pen.glow );
					xui::slider_float( "glow strength##pen", pen.glow_strength, 0.1f, 1.0f, "%.2f" );
					xui::color_picker( "can penetrate##pen", pen.can_penetrate_fill );
					xui::color_picker( "can pen outline##pen", pen.can_penetrate_outline );
					xui::color_picker( "blocked##pen", pen.blocked_fill );
					xui::color_picker( "blocked outline##pen", pen.blocked_outline );
					xui::end_popup( );
				}

				xui::layout::separator( );
				xui::checkbox( "bullet tracers", impacts.bullet_tracers );
				if ( xui::begin_popup( "##tracers_popup", 230.f ) )
				{
					static constexpr const char* tracer_styles[]{ "beam", "lightning", "helix wave", "stardust", "flame", "pulse rings", "prism ribbon" };
					xui::combo( "style##tracer", impacts.bullet_tracer_style.value, tracer_styles, std::size( tracer_styles ) );
					xui::slider_float( "width##tracer", impacts.bullet_tracer_width, 0.5f, 6.0f, "%.1fpx" );
					xui::slider_float( "duration##tracer", impacts.bullet_tracer_duration, 0.1f, 5.0f, "%.1fs" );
					xui::color_picker( "color##tracer", impacts.bullet_tracer_color );
					xui::end_popup( );
				}
				xui::layout::separator( );
				xui::checkbox( "bullet impacts", impacts.bullet_impact_effect );
				if ( xui::begin_popup( "##bulletfx_popup", 220.0f ) )
				{
					xui::combo( "type##bulletfx", impacts.bullet_impact_effect_type.value, detail::impact_types, 3 );

					const auto type = impacts.bullet_impact_effect_type.value;
					const auto show_overlay = type == settings::misc::impacts::bullet_impact_type::overlay ||
											  type == settings::misc::impacts::bullet_impact_type::both;
					const auto show_sparks = type == settings::misc::impacts::bullet_impact_type::sparks ||
											 type == settings::misc::impacts::bullet_impact_type::both;

					if ( show_overlay )
					{
						xui::slider_float( "duration##bulletfx", impacts.bullet_impact_effect_duration, 0.1f, 5.0f, "%.1fs" );
						xui::color_picker( "fill##bulletfx", impacts.bullet_impact_effect_fill_color );
						xui::color_picker( "edge##bulletfx", impacts.bullet_impact_effect_edge_color );
						xui::checkbox( "glow##bulletfx", impacts.bullet_impact_effect_glow );
						if ( impacts.bullet_impact_effect_glow )
						{
							xui::slider_float( "glow strength##bulletfx", impacts.bullet_impact_effect_glow_strength, 0.1f, 1.0f, "%.2f" );
						}
					}

					if ( show_sparks )
					{
						static constexpr const char* spark_styles[]{ "burst", "star", "shockwave", "electric" };
						xui::combo( "spark style##bulletfx", impacts.bullet_spark_style.value, spark_styles, 4 );
						xui::slider_float( "spark size##bulletfx", impacts.bullet_spark_size, 0.5f, 4.0f, "%.1fx" );
						xui::slider_int( "spark count##bulletfx", impacts.bullet_spark_count, 4, 24, "%d" );
						xui::color_picker( "spark##bulletfx", impacts.bullet_impact_effect_color_spark );
					}

					xui::end_popup( );
				}
				xui::checkbox( "dynamic light", dlights.enabled );
				if ( xui::begin_popup( "##dlight_popup", 220.0f ) )
				{
					xui::color_picker( "color##dl", dlights.color );
					xui::slider_float( "radius##dl", dlights.radius, 50.0f, 15000.0f, "%.0f" );
					xui::slider_float( "z offset##dl", dlights.z_offset, 0.0f, 100.0f, "%.0f" );
					xui::end_popup( );
				}
				xui::end_child( );
			}
		}

		// Subtab 2: View & Removals (Removals on Left, Camera & Viewmodel on Right)
		if ( subtab == 2 )
		{
			auto& rem = m.m_removals;
			auto& cam = m.m_camera;
			auto& vm = m.m_viewmodel_adjust;

			if ( xui::begin_child( "##misc_removals", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "remove scope overlay", rem.scope );
				xui::checkbox( "remove crosshair", rem.crosshair );
				xui::checkbox( "remove visual recoil", rem.recoil );
				xui::checkbox( "remove smoke", rem.smoke );
				xui::checkbox( "remove legs", rem.legs );
				xui::checkbox( "remove overhead info", rem.overhead );
				xui::checkbox( "remove decals", rem.decals );
				xui::checkbox( "remove 3d skybox", rem.skybox_3d );
				xui::checkbox( "remove horizon fog", rem.remove_fog );
				xui::checkbox( "remove skybox fog", rem.skybox_fog );
				xui::slider_float( "flashbang alpha##flash", rem.flash_alpha, 0.0f, 100.0f, "%.0f%%" );

				xui::end_child( );
			}

			xui::layout::set_cursor( right_x - wx, body_y - wy );

			if ( xui::begin_child( "##misc_camera", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "field of view", cam.change_fov );
				if ( xui::begin_popup( "##fov_popup", 220.0f ) )
				{
					xui::slider_float( "fov", cam.fov, 60.0f, 150.0f, "%.0f" );
					xui::checkbox( "override while scoped", cam.scoped_fov_override );
					xui::slider_float( "scoped fov", cam.scoped_fov, 10.0f, 150.0f, "%.0f" );
					xui::end_popup( );
				}

				xui::checkbox( "thirdperson", cam.thirdperson );
				if ( xui::begin_popup( "##tp_popup", 220.0f ) )
				{
					xui::slider_float( "distance", cam.thirdperson_distance, 35.0f, 200.0f, "%.0f" );
					xui::slider_float( "collision hull", cam.thirdperson_hull_size, 0.0f, 20.0f, "%.0f" );
					xui::end_popup( );
				}

				xui::checkbox( "aspect ratio", cam.change_aspect_ratio );
				if ( xui::begin_popup( "##ar_popup", 220.0f ) )
				{
					xui::slider_float( "ratio##ar", cam.aspect_ratio, 1.0f, 1.78f, "%.3f" );
					xui::end_popup( );
				}

				xui::layout::separator( );

				xui::checkbox( "viewmodel changer", vm.enabled );
				if ( xui::begin_popup( "##vm_popup", 220.0f ) )
				{
					xui::slider_float( "offset x", vm.offset_x, -10.0f, 10.0f, "%.1f" );
					xui::slider_float( "offset y", vm.offset_y, -10.0f, 10.0f, "%.1f" );
					xui::slider_float( "offset z", vm.offset_z, -10.0f, 10.0f, "%.1f" );
					xui::slider_float( "fov", vm.fov, 54.0f, 90.0f, "%.0f" );
					xui::end_popup( );
				}

				xui::end_child( );
			}
		}

		// Subtab 3: HUD (Custom Scope + Crosshair on Left, Velocity and Widgets on Right)
		if ( subtab == 3 )
		{
			auto& hud = m.m_hud;

			if ( xui::begin_child( "##misc_hud", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "custom scope", hud.m_scope.enabled );
				if ( xui::begin_popup( "##scope_popup", 235.0f ) )
				{
					xui::combo( "style##scope", hud.m_scope.style.value, detail::scope_styles, 5 );
					if ( hud.m_scope.style.value == 0 )
					{
						xui::checkbox( "classic black##scope", hud.m_scope.classic_black );
					}
					else
					{
						xui::checkbox( "spread gap##scope", hud.m_scope.spread_gap );
						xui::slider_float( "line length", hud.m_scope.line_length, 10.0f, 500.0f, "%.0f" );
					}
					xui::slider_float( "gap##scope", hud.m_scope.gap, 0.0f, 50.0f, "%.0f" );
					xui::slider_float( "thickness##scope", hud.m_scope.thickness, 0.5f, 5.0f, "%.2f" );
					xui::slider_float( "anim speed", hud.m_scope.anim_speed, 1.0f, 30.0f, "%.0f" );
					xui::checkbox( "outline##scope", hud.m_scope.outline );
					xui::checkbox( "center dot##scope", hud.m_scope.center_dot );
					if ( !( hud.m_scope.style.value == 0 && hud.m_scope.classic_black.value ) )
					{
						xui::color_picker( "color##scope", hud.m_scope.color );
					}
					if ( hud.m_scope.style.value == 2 || hud.m_scope.style.value == 4 )
					{
						xui::color_picker( "secondary color##scope", hud.m_scope.secondary_color );
					}
					if ( hud.m_scope.style.value != 0 )
					{
						xui::checkbox( "fade in##scope", hud.m_scope.fade_in );
						xui::layout::separator( );
						xui::checkbox( "glow##scope", hud.m_scope.glow );
						xui::slider_float( "glow strength##scope", hud.m_scope.glow_strength, 0.1f, 1.0f, "%.2f" );
					}
					xui::end_popup( );
				}

				xui::checkbox( "force sniper crosshair", hud.force_crosshair );
				xui::checkbox( "crosshair overlay", hud.m_crosshair.enabled );
				if ( xui::begin_popup( "##xhair_popup", 220.0f ) )
				{
					xui::slider_float( "size##xhair", hud.m_crosshair.size, 0.5f, 10.0f, "%.1f" );
					xui::slider_float( "outline##xhair", hud.m_crosshair.outline, 0.0f, 4.0f, "%.1f" );
					xui::color_picker( "color##xhair", hud.m_crosshair.color );
					xui::color_picker( "outline color##xhair", hud.m_crosshair.outline_color );
					xui::end_popup( );
				}

				xui::end_child( );
			}

			xui::layout::set_cursor( right_x - wx, body_y - wy );

			if ( xui::begin_child( "##misc_velocity_widgets", col_w, this->m_body_h, true ) )
			{
				xui::checkbox( "velocity counter", hud.m_velocity.counter );
				xui::checkbox( "velocity graph", hud.m_velocity.chart );
				if ( xui::begin_popup( "##velocity_hud_popup", 220.0f ) )
				{
					xui::color_picker( "color##velocity", hud.m_velocity.color );
					xui::slider_float( "bottom offset", hud.m_velocity.bottom_offset, 20.0f, 200.0f, "%.0f" );
					xui::slider_float( "chart width", hud.m_velocity.chart_width, 120.0f, 320.0f, "%.0f" );
					xui::slider_float( "chart height", hud.m_velocity.chart_height, 24.0f, 80.0f, "%.0f" );
					xui::end_popup( );
				}

				xui::layout::separator( );
				xui::checkbox( "watermark", m.m_watermark.enabled );
				if ( xui::begin_popup( "##watermark_popup", 200.0f ) )
				{
					xui::checkbox( "fps##wm", m.m_watermark.show_fps );
					xui::checkbox( "ping##wm", m.m_watermark.show_ping );
					xui::checkbox( "time##wm", m.m_watermark.show_time );
					xui::checkbox( "user##wm", m.m_watermark.show_user );
					xui::checkbox( "map##wm", m.m_watermark.show_map );
					xui::checkbox( "tick rate##wm", m.m_watermark.show_tick );
					xui::checkbox( "velocity##wm", m.m_watermark.show_velocity );
					xui::end_popup( );
				}

				xui::checkbox( "spotify player", m.m_spotify.enabled );
				if ( xui::begin_popup( "##spotify_popup", 200.0f ) )
				{
					xui::checkbox( "show controls##sp", m.m_spotify.show_controls );
					xui::end_popup( );
				}

				xui::end_child( );
			}
		}
	}

} // namespace rendering
