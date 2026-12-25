
// ================================================================================
// Uploaded to @imguisource_bot
// Sub: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Sub: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <pch/platform.hpp>
#include <core/settings.hpp>

#include <core/rendering/rendering.hpp>

namespace rendering {

	namespace detail {

		constexpr const char* hitbox_names_legit[]{ "head", "chest", "stomach", "arms", "legs" };
		constexpr const char* priority_groups[]{
			"closest", hitbox_names_legit[0], hitbox_names_legit[1],
			hitbox_names_legit[2], hitbox_names_legit[3], hitbox_names_legit[4]
		};

	} // namespace detail

	void menu::draw_legitbot( float group_w ) const
	{
		auto& s = settings::g_combat;
		auto& lb = s.m_legitbot;
		auto& wg = lb.groups[ this->m_subtab ];

		const auto wx = this->m_x;
		const auto wy = this->m_y;
		const auto content_x = this->m_body_x;
		const auto body_y = this->m_body_y;
		const auto content_w = this->m_body_w;
		const auto col_w = ( content_w - tokens::gap ) * 0.5f;
		const auto right_x = content_x + col_w + tokens::gap;

		xui::layout::set_cursor( content_x - wx, body_y - wy );

		if ( xui::begin_child( "##legitbot_master", lb.enabled.value ? col_w : content_w ) )
		{
			xui::checkbox( "enabled", lb.enabled );
			xui::end_child( );
		}

		if ( !lb.enabled.value )
		{
			return;
		}

		if ( xui::begin_child( "##legitbot_aimbot", col_w ) )
		{
			xui::checkbox( "aimbot", wg.aimbot );

			static constexpr const char* fov_modes[]{ "crosshair", "hitbox surface" };
			xui::combo( "fov mode##lb", wg.fov_mode.value, fov_modes, 2 );
			xui::slider_float( "fov", wg.fov, 0.5f, 30.0f, "%.1f°" );
			xui::slider_int( "smooth", wg.smooth, 0, 100, "%d" );
			xui::multicombo( "hitboxes", wg.hitboxes, detail::hitbox_names_legit, std::size( detail::hitbox_names_legit ) );
			xui::combo( "priority", wg.priority_group.value, detail::priority_groups, std::size( detail::priority_groups ) );

			xui::checkbox( "anti-preaim", wg.anti_preaim );
			if ( xui::begin_popup( "##antipreaim_popup", 220.0f ) )
			{
				xui::slider_int( "visible delay##ap", wg.anti_preaim_delay, 0, 300, "%d ms" );
				xui::end_popup( );
			}

			xui::checkbox( "draw fov", wg.visualize_fov );

			if ( xui::begin_popup( "##fov_color_popup", 220.0f ) )
			{
				xui::color_picker( "color##fov", wg.fov_color );
				xui::end_popup( );
			}

			xui::end_child( );
		}

		if ( xui::begin_child( "##legitbot_rcs", col_w ) )
		{
			xui::checkbox( "rcs", wg.rcs );
			xui::checkbox( "standalone rcs", wg.standalone_rcs );

			xui::end_child( );
		}

		xui::layout::set_cursor( right_x - wx, body_y - wy );

		if ( xui::begin_child( "##legitbot_triggerbot", col_w ) )
		{
			xui::checkbox( "triggerbot", wg.triggerbot );
			xui::slider_int( "delay", wg.trigger_delay, 0, 250, "%d ms" );
			xui::slider_int( "hitchance", wg.trigger_hitchance, 0, 100, "%d%%" );

			xui::checkbox( "head only", wg.trigger_head_only );
			xui::checkbox( "seed prediction", wg.give_me_your_seed );

			xui::end_child( );
		}

		if ( xui::begin_child( "##legitbot_other", col_w ) )
		{
			xui::checkbox( "autowall", wg.autowall );
			if ( xui::begin_popup( "##aw_popup", 220.0f ) )
			{
				xui::slider_int( "min damage##aw", wg.min_damage, 1, 125, "%d" );
				xui::end_popup( );
			}

			xui::end_child( );
		}
	}

} // namespace rendering
