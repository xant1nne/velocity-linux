
// ================================================================================
// Источник: @imguisource_bot | ImGui Source: @ImGui_Source_FIXNEY | shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <utilities/fnv1a.hpp>
#include <utilities/math/math.hpp>
#include <optional>
#include <cstdint>
#include <string_view>
namespace velocity::game {
	struct combat_field {
		std::uint64_t key;
		consteval combat_field( std::string_view owner, std::string_view name ) : key( ( std::uint64_t( fnv1a::hash( owner.data( ), owner.size( ) ) ) << 32 ) | fnv1a::hash( name.data( ), name.size( ) ) ) { }
	};
	struct ballistic_surface { float penetration{}, damage{}; std::uint16_t material{}; };
	struct ballistic_surface_binding {
		std::uintptr_t storage{}, vtable{};
		std::uint32_t index{}, count{}, entries{}, stride{}, penetration{}, damage{}, material{};
	};
	[[nodiscard]] std::optional<ballistic_surface> read_ballistic_surface( std::uintptr_t surface, const ballistic_surface_binding& binding );
	[[nodiscard]] std::optional<ballistic_surface> read_ballistic_surface( std::uintptr_t surface );
	void poll_combat_bindings( );
	[[nodiscard]] std::optional<math::vector2> native_calculate_spread( int seed, float inaccuracy, float spread, float recoil, int item, int bullets, int mode );
	[[nodiscard]] std::optional<std::uint32_t> native_spread_seed( const math::vector3& angles, int tick );
	void record_spread_diagnostic( int command, int tick, std::uintptr_t pawn, std::uintptr_t weapon, const math::vector3& corrected, const math::vector3& punch, const math::vector3& eye, const math::vector3& target, int item, float inaccuracy, float spread, float recoil );
	int enter_spread_prediction( int command );
	void leave_spread_prediction( int previous );
	[[nodiscard]] std::optional<float> native_weapon_spread( std::uintptr_t weapon );
	[[nodiscard]] std::optional<float> native_weapon_inaccuracy( std::uintptr_t weapon, bool update );
	[[nodiscard]] std::optional<math::vector3> native_aim_punch( std::uintptr_t pawn );
	[[nodiscard]] std::optional<math::vector3> native_shot_punch( std::uintptr_t pawn, int tick, float fraction );
	[[nodiscard]] bool combat_bindings_ready( );
	// Only use offsets after combat_bindings_ready(). No scanning or locks in callbacks.
	[[nodiscard]] std::uint32_t combat_offset( combat_field field );
}
