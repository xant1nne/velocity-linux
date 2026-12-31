#include <pch/platform.hpp>
#include <core/settings.hpp>

#include <core/rendering/rendering.hpp>
#include <utilities/cstypes.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rendering {

	namespace detail {

		constexpr const char* hitbox_names[]{ "head", "chest", "stomach", "arms", "legs", "feet" };
		constexpr const char* pitch_items[]{ "none", "down", "up" };

	} // namespace detail

	void menu::draw_ragebot( float group_w ) const
	{
		auto& s = settings::g_combat;
		auto& rb = s.m_ragebot;
		auto& aa = s.m_antiaim;
		auto& qp = s.m_quickpeek;
		auto& dp = s.m_duckpeek;
		auto& zb = s.m_zeusbot;
		auto& kb = s.m_knifebot;
		auto& autos = s.m_autos;
		auto& lg = s.m_lagcomp;

		auto& wg = rb.groups[ this->m_subtab ];

		const auto wx = this->m_x;
		const auto wy = this->m_y;
		const auto content_x = this->m_body_x;
		const auto body_y = this->m_body_y;
		const auto content_w = this->m_body_w;
		const auto col_w = ( content_w - tokens::gap ) * 0.5f;
		const auto right_x = content_x + col_w + tokens::gap;

		xui::layout::set_cursor( content_x - wx, body_y - wy );

		const auto heading = []( std::string_view label ) {
			xui::layout::separator();
			xui::text(label, xui::ctx().style.text);
		};
		if ( xui::begin_child( "##ragebot_aimbot", col_w, this->m_body_h, true ) )
		{
			xui::checkbox( "enabled", rb.enabled );
			xui::checkbox( "silent", wg.silent );
			static constexpr const char* spread_modes[]{ "none", "seed check", "nospread" };
			if ( wg.spread_mode.value == 0 && wg.no_spread.value ) wg.spread_mode.value = 2;
			xui::combo( "spread##rb", wg.spread_mode.value, spread_modes, 3 );
			wg.no_spread.value = ( wg.spread_mode.value == 2 );

			xui::checkbox( "autostop", wg.autostop );
			if ( wg.autostop.value )
			{
				static constexpr const char* stop_options[]{ "stop in air", "early", "between shots", "full stop" };
				bool selected[]{ wg.autostop_in_air.value, wg.autostop_early.value,
					wg.autostop_between_shots.value, wg.autostop_full_stop.value };
				if ( xui::multicombo( "autostop options", selected, stop_options, 4 ) )
				{
					wg.autostop_in_air.value = selected[0];
					wg.autostop_early.value = selected[1];
					wg.autostop_between_shots.value = selected[2];
					wg.autostop_full_stop.value = selected[3];
				}
			}
			if ( this->m_subtab == 4 )
			{
				xui::checkbox( "autoscope", autos.scope );
			}
			xui::slider_float( "fov", wg.max_fov, 1.0f, 180.0f, "%.0f°" );
			xui::slider_int( "hitchance", wg.hitchance, 0, 100, "%d%%", true );
			if ( xui::begin_popup( "##hitchance_settings", 220.0f ) )
			{
				xui::checkbox( "force shot", wg.force_shot );
				xui::end_popup( );
			}
			xui::slider_int( "mindamage", wg.min_damage, 5, 125, "%d" );

			xui::checkbox( "hitchance override", wg.hitchance_override );
			if ( xui::begin_popup( "##hitchance_popup", 220.0f ) )
			{
				xui::slider_int( "value##hc", wg.hitchance_override_value, 0, 100, "%d%%" );
				xui::end_popup( );
			}

			xui::checkbox( "mindamage override", wg.min_damage_override );
			if ( xui::begin_popup( "##mindamage_popup", 220.0f ) )
			{
				xui::slider_int( "value##md", wg.min_damage_override_value, 0, 130, "%d" );
				xui::end_popup( );
			}

			heading("targeting");
			static constexpr const char* target_modes[]{ "damage", "crosshair", "distance", "lowest hp" };
			xui::combo( "target selection", wg.target_selection.value, target_modes, 4 );
			xui::multicombo( "hitboxes", wg.hitboxes, detail::hitbox_names, 6 );
			xui::checkbox( "force bodyaim", wg.body_aim );
			{
				static constexpr const char* baim_conds[]{ "lethal", "in air" };
				bool baim_sel[]{ wg.prefer_baim_lethal.value, wg.prefer_baim_air.value };
				if ( xui::multicombo( "prefer bodyaim", baim_sel, baim_conds, 2 ) )
				{
					wg.prefer_baim_lethal.value = baim_sel[ 0 ];
					wg.prefer_baim_air.value = baim_sel[ 1 ];
				}
			}
			xui::slider_int( "bodyaim hp", wg.prefer_baim_hp, 0, 99, wg.prefer_baim_hp.value > 0 ? "<= %d hp" : "off" );
			xui::slider_float( "head scale", wg.head_pointscale, 0.0f, 100.0f, "%.0f%%" );
			xui::slider_float( "body scale", wg.body_pointscale, 0.0f, 100.0f, "%.0f%%" );
			wg.pointscale.value = wg.body_pointscale.value;
			xui::checkbox( "dynamic point scale", wg.dynamic_pointscale );
			xui::checkbox( "debug multipoints", wg.debug_multipoints );

			xui::end_child( );
		}

		xui::layout::set_cursor( right_x - wx, body_y - wy );

		if ( xui::begin_child( "##ragebot_timing", col_w, this->m_body_h, true ) )
		{
			xui::checkbox( "backtrack", rb.backtrack );
			if ( xui::begin_popup( "##backtrack_settings", 220.0f ) )
			{
				int ticks = std::clamp( int( std::lround( rb.backtrack_limit_ms.value / settings::combat::ragebot::history_tick_ms ) ),
					settings::combat::ragebot::history_min_ticks, settings::combat::ragebot::history_max_ticks );
				const auto format = std::string{ "%d ticks (~" } + std::to_string( int( std::lround( ticks * settings::combat::ragebot::history_tick_ms ) ) ) + " ms)";
				if ( xui::slider_int( "limit", ticks, settings::combat::ragebot::history_min_ticks, settings::combat::ragebot::history_max_ticks, format ) )
					rb.backtrack_limit_ms.value = int( std::lround( ticks * settings::combat::ragebot::history_tick_ms ) );
				xui::end_popup( );
			}
			xui::checkbox( "extrapolation", lg.extrapolation );
			if ( xui::begin_popup( "##extrapolation_settings", 220.0f ) )
			{
				const auto ticks = std::clamp( lg.max_extrapolate_ticks.value, 0, settings::combat::lagcomp_settings::max_prediction_ticks );
				const auto format = std::string{ "%d ticks (~" } + std::to_string( int( std::lround( ticks * settings::combat::ragebot::history_tick_ms ) ) ) + " ms)";
				xui::slider_int( "prediction limit", lg.max_extrapolate_ticks, 0, settings::combat::lagcomp_settings::max_prediction_ticks, format );
				xui::end_popup( );
			}
			xui::slider_int( "fire delay", rb.fire_delay_ms, 0, 1000, "%d ms" );

			heading("anti-aim");
			xui::checkbox( "anti aim", aa.enabled );

			xui::combo( "pitch", aa.pitch.value, detail::pitch_items, 3 );

			using yaw_mode = settings::combat::antiaim::yaw_mode;
			constexpr const char* yaw_items[]{ "at target", "freestanding", "custom", "spin" };
			constexpr yaw_mode yaw_modes[]{ yaw_mode::at_target, yaw_mode::freestanding, yaw_mode::custom, yaw_mode::spin };
			enum class yaw_item { at_target, freestanding, custom, spin };
			auto yaw_selection = aa.yaw == yaw_mode::freestanding ? yaw_item::freestanding :
				aa.yaw == yaw_mode::custom ? yaw_item::custom : aa.yaw == yaw_mode::spin ? yaw_item::spin : yaw_item::at_target;
			xui::combo( "yaw", yaw_selection, yaw_items, std::size( yaw_items ) );
			aa.yaw = yaw_modes[ static_cast<int>( yaw_selection ) ];
			if ( aa.yaw == settings::combat::antiaim::yaw_mode::custom )
			{
				xui::slider_float( "yaw degrees", aa.yaw_degrees, -180.0f, 180.0f, "%.0f" );
			}

			if ( aa.yaw == yaw_mode::spin )
				xui::slider_float( "degrees per second", aa.spin_speed, 30.0f, 1440.0f, "%.0f" );

			constexpr const char* jitter_items[]{ "off", "center", "offset", "random", "3-way" };
			xui::combo( "jitter", aa.jitter.value, jitter_items, 5 );
			if ( aa.jitter.value != settings::combat::antiaim::jitter_mode::off )
				xui::slider_float( "jitter range", aa.jitter_range, -180.0f, 180.0f, "%.0f°" );

			xui::checkbox( "compensate roll", aa.auto_yaw_adjust );
			xui::checkbox( "force left", aa.manual_left );
			xui::checkbox( "force right", aa.manual_right );
			xui::checkbox( "force back", aa.manual_back );
			xui::checkbox( "hide shots", aa.hide_shots );
			xui::checkbox( "avoid backstab", aa.avoid_backstab );
			xui::checkbox( "direction indicator", aa.direction_indicator );

			if ( xui::begin_popup( "##aa_indicator", 220.0f ) )
			{
				xui::color_picker( "color##aa_ind", aa.direction_indicator_color );
				xui::checkbox( "glow##aa_ind", aa.direction_indicator_glow );
				xui::slider_float( "glow strength##aa_ind", aa.direction_indicator_glow_strength, 0.1f, 1.0f, "%.2f" );
				xui::end_popup( );
			}

			heading("other weapons");
			xui::checkbox( "auto revolver", autos.revolver );
			if ( xui::begin_popup( "##revolver_mode", 220.f ) ) {
				constexpr const char* modes[]{"primary", "secondary"};
				xui::combo("fire mode", autos.revolver_mode.value, modes, 2);
				xui::end_popup();
			}

			xui::checkbox( "zeusbot", zb.enabled );
			if ( xui::begin_popup( "##zb_settings", 220.0f ) )
			{
				xui::slider_float( "max fov##zb", zb.max_fov, 1, 180, "%.0f°" );
				xui::checkbox( "drop after##zb", zb.drop_after );
				xui::end_popup( );
			}

			xui::checkbox( "knifebot", kb.enabled );
			if ( xui::begin_popup( "##kb_settings", 220.0f ) )
			{
				xui::slider_float( "max fov##kb", kb.max_fov, 1, 180, "%.0f°" );
				xui::end_popup( );
			}

			heading("peek assistance");
			xui::checkbox( "quick peek assist", qp.enabled );
			if ( xui::begin_popup( "##qp_colors", 220.0f ) )
			{
				const char* retreat_modes[]{ "on key", "on shot" };
				xui::combo( "retreat mode", qp.retreat_mode.value, retreat_modes, 2 );
				xui::color_picker( "base color##qp", qp.color );
				xui::color_picker( "retracting color##qp", qp.retrack_color );
				xui::end_popup( );
			}

			xui::checkbox( "duck peek assist", dp.enabled );

			xui::end_child( );
		}
	}

} // namespace rendering
