
// ================================================================================
// --------------------------------------------------
// * Telegram Bot: @imguisource_bot
// * ImGui Source: t.me/ImGui_Source_FIXNEY
// * shit src 🧨: t.me/il2cpp_src
// --------------------------------------------------
// ================================================================================

#pragma once
#include <array>
#include <cstdint>
namespace velocity::game {

	struct flash_render_view {
		std::array<std::uint32_t, 7> words;
	};

	void update_flash_options( );
} // namespace velocity::game
