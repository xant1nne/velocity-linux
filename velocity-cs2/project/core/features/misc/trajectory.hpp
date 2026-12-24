
// ================================================================================
// Все обновления тут:
// Бот: https://t.me/imguisource_bot
// Канал: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй: https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <cstdint>
#include <optional>
namespace xdraw {
	class draw_list;
}
namespace velocity::game {
	// Cold discovery runs on the diagnostics worker, never on the render thread.
	void poll_trajectory_bindings( );
	void update_trajectory( );
	[[nodiscard]] std::optional<math::vector3> straight_throw_preview_velocity(
		std::uint64_t local, std::uint32_t weapon, std::uintptr_t pawn, float yaw, const math::vector3& velocity );
	void draw_trajectory( xdraw::draw_list& list );
	bool trajectory_active( );
} // namespace velocity::game
