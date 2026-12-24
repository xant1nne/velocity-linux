
// ================================================================================
// Exclusive release:
// TG Bot: t.me/imguisource_bot
// TG 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// TG 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/input_keys.hpp>
namespace config::legacy {

	constexpr int import_key( int key )
	{
		if ( key >= 0x41 && key <= 0x5a )
		{
			return SDL_SCANCODE_A + key - 0x41;
		}
		if ( key >= 0x31 && key <= 0x39 )
		{
			return SDL_SCANCODE_1 + key - 0x31;
		}
		if ( key >= 0x70 && key <= 0x7b )
		{
			return SDL_SCANCODE_F1 + key - 0x70;
		}
		if ( key >= 0x7c && key <= 0x87 )
		{
			return SDL_SCANCODE_F13 + key - 0x7c;
		}
		if ( key >= 0x61 && key <= 0x69 )
		{
			return SDL_SCANCODE_KP_1 + key - 0x61;
		}
		switch ( key )
		{
		case 0:
			return SDL_SCANCODE_UNKNOWN;
		case 1:
			return input_keys::mouse_left;
		case 2:
			return input_keys::mouse_right;
		case 4:
			return input_keys::mouse_middle;
		case 5:
			return input_keys::mouse_x1;
		case 6:
			return input_keys::mouse_x2;
		case 8:
			return SDL_SCANCODE_BACKSPACE;
		case 9:
			return SDL_SCANCODE_TAB;
		case 13:
			return SDL_SCANCODE_RETURN;
		case 16:
		case 160:
			return SDL_SCANCODE_LSHIFT;
		case 17:
		case 162:
			return SDL_SCANCODE_LCTRL;
		case 18:
		case 164:
			return SDL_SCANCODE_LALT;
		case 161:
			return SDL_SCANCODE_RSHIFT;
		case 163:
			return SDL_SCANCODE_RCTRL;
		case 165:
			return SDL_SCANCODE_RALT;
		case 19:
			return SDL_SCANCODE_PAUSE;
		case 20:
			return SDL_SCANCODE_CAPSLOCK;
		case 27:
			return SDL_SCANCODE_ESCAPE;
		case 32:
			return SDL_SCANCODE_SPACE;
		case 33:
			return SDL_SCANCODE_PAGEUP;
		case 34:
			return SDL_SCANCODE_PAGEDOWN;
		case 35:
			return SDL_SCANCODE_END;
		case 36:
			return SDL_SCANCODE_HOME;
		case 37:
			return SDL_SCANCODE_LEFT;
		case 38:
			return SDL_SCANCODE_UP;
		case 39:
			return SDL_SCANCODE_RIGHT;
		case 40:
			return SDL_SCANCODE_DOWN;
		case 45:
			return SDL_SCANCODE_INSERT;
		case 46:
			return SDL_SCANCODE_DELETE;
		case 48:
			return SDL_SCANCODE_0;
		case 91:
			return SDL_SCANCODE_LGUI;
		case 92:
			return SDL_SCANCODE_RGUI;
		case 93:
			return SDL_SCANCODE_APPLICATION;
		case 96:
			return SDL_SCANCODE_KP_0;
		case 106:
			return SDL_SCANCODE_KP_MULTIPLY;
		case 107:
			return SDL_SCANCODE_KP_PLUS;
		case 109:
			return SDL_SCANCODE_KP_MINUS;
		case 110:
			return SDL_SCANCODE_KP_DECIMAL;
		case 111:
			return SDL_SCANCODE_KP_DIVIDE;
		case 144:
			return SDL_SCANCODE_NUMLOCKCLEAR;
		case 145:
			return SDL_SCANCODE_SCROLLLOCK;
		case 186:
			return SDL_SCANCODE_SEMICOLON;
		case 187:
			return SDL_SCANCODE_EQUALS;
		case 188:
			return SDL_SCANCODE_COMMA;
		case 189:
			return SDL_SCANCODE_MINUS;
		case 190:
			return SDL_SCANCODE_PERIOD;
		case 191:
			return SDL_SCANCODE_SLASH;
		case 192:
			return SDL_SCANCODE_GRAVE;
		case 219:
			return SDL_SCANCODE_LEFTBRACKET;
		case 220:
			return SDL_SCANCODE_BACKSLASH;
		case 221:
			return SDL_SCANCODE_RIGHTBRACKET;
		case 222:
			return SDL_SCANCODE_APOSTROPHE;
		default:
			return SDL_SCANCODE_UNKNOWN;
		}
	}
} // namespace config::legacy
