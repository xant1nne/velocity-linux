
// ================================================================================
// Telegram bot: t.me/imguisource_bot
// Telegram channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Telegram channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/features/esp/visuals.hpp>
#include <core/systems/hitboxes.hpp>
#include <cstdint>
#include <cstring>

namespace features::combat {
	// The penetration scan depends on this node's hitboxes and every bone.
	// Exact comparison permits reuse without approximating nearby positions.
	inline bool same_record_pose( std::uintptr_t a_node, const velocity::game::bone_data* a, int a_count,
		std::uintptr_t b_node, const velocity::game::bone_data* b, int b_count )
	{
		return a_node == b_node && a && b && a_count == b_count && a_count >= 0 && a_count <= 128 &&
			std::memcmp( a, b, std::size_t(a_count) * sizeof(*a) ) == 0;
	}
	inline bool same_hitbox_pose( std::uintptr_t a_node, const velocity::game::bone_data* a, int a_count,
		std::uintptr_t b_node, const velocity::game::bone_data* b, int b_count, const velocity::game::hitbox_set& hitboxes )
	{
		if ( !a_node || a_node != b_node || !a || !b || a_count != b_count || a_count <= 0 || a_count > 128 || hitboxes.count <= 0 || hitboxes.count > 20 ) return false;
		for ( const auto& box : hitboxes ) {
			if ( box.bone < 0 || box.bone >= a_count ) continue;
			const auto& x = a[box.bone]; const auto& y = b[box.bone];
			if ( std::memcmp( &x.position, &y.position, sizeof(x.position) ) != 0 ) return false;
			if ( !box.translation_only && std::memcmp( &x.rotation, &y.rotation, sizeof(x.rotation) ) != 0 ) return false;
		}
		return true;
	}
}
