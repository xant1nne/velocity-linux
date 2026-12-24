
// ================================================================================
// Все обновления тут:
// Бот: https://t.me/imguisource_bot
// Канал: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй: https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <array>
#include <cstdint>

namespace velocity::game {
	struct hitbox_entry {
		math::vector3 mins{ };
		math::vector3 maxs{ };
		float radius{ };
		int bone{ -1 };
		int index{ -1 };
		std::uint8_t shape_type{ };
		bool translation_only{ };
	};

	struct hitbox_set {
		std::array<hitbox_entry, 20> entries{ };
		int count{ };

		[[nodiscard]] const hitbox_entry* begin( ) const { return entries.data( ); }
		[[nodiscard]] const hitbox_entry* end( ) const { return entries.data( ) + count; }
	};

	[[nodiscard]] hitbox_set query_hitboxes( std::uintptr_t game_scene_node );
	[[nodiscard]] int hitgroup_from_hitbox( int hitbox );
	[[nodiscard]] const char* hitgroup_to_name( int hitgroup );
} // namespace velocity::game
