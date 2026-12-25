
// ================================================================================
// Package distributed via @imguisource_bot
// Channel ImGui Source: @ImGui_Source_FIXNEY
// Channel shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <array>
#include <cstdint>
namespace features::esp::player {
	enum class chams_target { enemy, team, local, enemy_ragdoll, team_ragdoll, local_ragdoll, arms, weapon, item_pistol, item_smg, item_rifle, item_shotgun, item_sniper, item_utility, backtrack, onshot, count };
	struct chams_layer { bool enabled{ }; int material{ }; std::uint32_t color{ }; bool operator==( const chams_layer& ) const = default; };
	struct chams_config { bool enabled{ }; std::array<chams_layer, 3> layers; bool operator==( const chams_config& ) const = default; };
	struct chams_options {
		std::uint32_t pawn{ };
		int team{ };
		bool team_mode{ true };
		float onshot_fade{ .8f };
		std::array<chams_config, int( chams_target::count )> targets;
		bool operator==( const chams_options& ) const = default;
	};
	inline constexpr int k_cham_material_slots = 20;
	[[nodiscard]] inline bool is_additive_cham( int material ) noexcept
	{
		const int base = material % 10;
		return base == 3 || base == 5 || base == 6 || base == 8; // glow, outlines, wireframe, electric
	}
	[[nodiscard]] inline std::array<int, 4> plan_chams( const chams_config& config, std::uint32_t materials )
	{
		std::array<int, 4> result{ -2, -2, -2, -2 };
		int count=0;
		const auto available=[&](int i) { const auto& layer=config.layers[i]; return config.enabled && layer.enabled && layer.material>=0 && layer.material<k_cham_material_slots && (materials & (1u<<layer.material)); };
		const bool base=(available(0) && !is_additive_cham(config.layers[0].material)) || (available(1) && !is_additive_cham(config.layers[1].material));
		if (!base) result[count++]=-1;
		for (int i:{1,0}) if (available(i) && !is_additive_cham(config.layers[i].material)) result[count++]=i;
		for (int i:{1,0}) if (available(i) && is_additive_cham(config.layers[i].material)) result[count++]=i;
		if (available(2)) result[count++]=2;
		return result;
	}
	[[nodiscard]] bool disable_scene_pvs( std::uintptr_t object );
	void update_chams( const chams_options& );
	void update_history_scene( );
}
