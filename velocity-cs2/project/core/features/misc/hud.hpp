
// ================================================================================
// Official Telegram Bot: t.me/imguisource_bot
// Official Channels:
// 1. ImGui Source -> t.me/ImGui_Source_FIXNEY
// 2. shit src 🧨 -> t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <core/features/misc/scope.hpp>
#include <external/xdraw/xdraw.hpp>
namespace velocity::game {
	class hud {
	public:
		void draw( xdraw::draw_list& list, const std::optional<local_player>& local,
				   const std::optional<scope_frame>& scope = { } );
		[[nodiscard]] bool wants_scope_sample( ) const
		{
			return m_scope_update_frame >= 1 || m_cached_spread_pixels <= 0;
		}
		[[nodiscard]] float scope_animation( ) const
		{
			return m_scope_anim;
		}
		void reset( );

	private:
		void do_scope( xdraw::draw_list&, float cx, float cy, float screen_h, const std::optional<scope_frame>& );
		float m_scope_anim{ }, m_cached_spread_pixels{ }, m_spread_smooth{ };
		int m_scope_update_frame{ };
		std::uint32_t scope_weapon_{ };
		void do_crosshair( xdraw::draw_list& list, float cx, float cy ) const;
		void do_velocity( xdraw::draw_list& list, float cx, float screen_h, const math::vector3& velocity );
		static constexpr std::size_t k_velocity_history = 120;
		std::array<float, k_velocity_history> m_velocity_history{ };
		std::size_t m_velocity_history_head{ }, m_velocity_history_count{ };
		float m_velocity_smoothed{ }, m_velocity_scale{ 50.f };
		std::uint64_t identity_{ };
		bool active_{ }, scoped_{ };
	};
	[[nodiscard]] bool hud_active( );
	void draw_game_hud( );
	void reset_game_hud( );
} // namespace velocity::game
