
// ================================================================================
// Telegram:
// - Bot: https://t.me/imguisource_bot
// - ImGui Source: https://t.me/ImGui_Source_FIXNEY
// - shit src 🧨: https://t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <external/xdraw/vulkan_renderer.hpp>
#include <external/xdraw/xdraw.hpp>
#include <span>
#include <unordered_map>
namespace velocity::game {
	class other_overlay {
		std::unordered_map<std::uint64_t, std::shared_ptr<xdraw::texture>> avatars_;
		std::shared_ptr<xdraw::texture> eye_icon_;
		bool steam_ready_{ };
		std::chrono::steady_clock::time_point next_steam_attempt_{ };
		xdraw::texture* avatar( std::uint64_t );

	public:
		void clear( );
		void draw_bomb( xdraw::draw_list&, const bomb_frame& );
		void draw_spectators( xdraw::draw_list&, std::span<const spectator_frame> );
	};
	void clear_other_visuals( );
	void draw_other_visuals( xdraw::draw_list&, std::span<const spectator_frame>, const std::optional<bomb_frame>& );
} // namespace velocity::game
