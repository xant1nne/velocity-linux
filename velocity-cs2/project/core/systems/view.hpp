
// ================================================================================
// TG: @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <core/systems/input_angles.hpp>

namespace velocity::game {
	[[nodiscard]] std::optional<input_angle_binding> current_input_angle_binding( );
	[[nodiscard]] bool set_camera_thirdperson( bool enabled, std::uint32_t pawn, const math::vector3& angles, float distance = 30.f, bool firstperson_override = false );
	struct eye_position_layout { std::uint32_t scene, origin, view, x, y, z; };
	[[nodiscard]] std::optional<math::vector3> read_eye_position( const entity_record& pawn, const eye_position_layout& layout );
	[[nodiscard]] std::optional<math::vector3> read_eye_position( const entity_record& pawn );
} // namespace velocity::game
