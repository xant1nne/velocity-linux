
// ================================================================================
// [TG] @imguisource_bot -> @ImGui_Source_FIXNEY (ImGui Source) -> @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
#include <cstdint>

namespace features::combat {
	enum class shot_target_status {
		valid, identity_changed, health_unavailable, dead, scene_unavailable, scene_changed
	};

	inline shot_target_status validate_shot_target( std::uintptr_t resolved_pawn, std::uintptr_t expected_pawn,
		std::uintptr_t expected_scene, std::uint32_t health_offset, std::uint32_t scene_offset )
	{
		if ( !resolved_pawn || resolved_pawn != expected_pawn ) return shot_target_status::identity_changed;
		const auto health = health_offset ? memory::safe_read<int>( resolved_pawn + health_offset ) : std::nullopt;
		if ( !health ) return shot_target_status::health_unavailable;
		if ( *health <= 0 ) return shot_target_status::dead;
		if ( !scene_offset || !expected_scene ) return shot_target_status::scene_unavailable;
		const auto scene = memory::safe_read<std::uintptr_t>( resolved_pawn + scene_offset );
		if ( !scene ) return shot_target_status::scene_unavailable;
		return *scene == expected_scene ? shot_target_status::valid : shot_target_status::scene_changed;
	}
}
