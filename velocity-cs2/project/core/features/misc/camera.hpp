
// ================================================================================
// Protected source: @imguisource_bot
// Official channels: t.me/ImGui_Source_FIXNEY & t.me/il2cpp_src
// ================================================================================

#pragma once
#include <cstdint>
#include <optional>
#include <utilities/math/math.hpp>

namespace velocity::game {
	void poll_camera_bindings( );
	[[nodiscard]] std::uintptr_t current_camera_object( );
	[[nodiscard]] std::optional<float> current_camera_fov( );
	struct camera_projection { math::matrix4x4 matrix{}; math::vector3 origin{}, angles{}, local_origin{}; };
	[[nodiscard]] std::optional<camera_projection> current_camera_projection( );
	void update_camera( );
	[[nodiscard]] float duckpeek_viewmodel_delta( std::uintptr_t pawn );
} // namespace velocity::game
