
// ================================================================================
// Protected source: @imguisource_bot
// Official channels: t.me/ImGui_Source_FIXNEY & t.me/il2cpp_src
// ================================================================================

#pragma once
#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_mouse.h>
namespace input_keys {
	inline constexpr int mouse_left = SDL_SCANCODE_COUNT + SDL_BUTTON_LEFT;
	inline constexpr int mouse_right = SDL_SCANCODE_COUNT + SDL_BUTTON_RIGHT;
	inline constexpr int mouse_middle = SDL_SCANCODE_COUNT + SDL_BUTTON_MIDDLE;
	inline constexpr int mouse_x1 = SDL_SCANCODE_COUNT + SDL_BUTTON_X1;
	inline constexpr int mouse_x2 = SDL_SCANCODE_COUNT + SDL_BUTTON_X2;
	constexpr bool valid( int key )
	{
		return ( key >= SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT ) || ( key >= mouse_left && key <= mouse_x2 );
	}
} // namespace input_keys
