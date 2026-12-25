#pragma once
#include <array>
#include <cstdint>
namespace velocity::game {

	struct flash_render_view {
		std::array<std::uint32_t, 7> words;
	};

	void update_flash_options( );
} // namespace velocity::game
