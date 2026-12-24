
// ================================================================================
// Проверенные сурсы в боте @imguisource_bot
// Официальный канал: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй канал: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <cstdint>

namespace velocity::game {
	void update_player_visibility( const math::vector3& camera, std::uint32_t viewer );
	[[nodiscard]] bool player_visible( std::uint32_t controller, std::uint32_t pawn, std::uint32_t viewer );
} // namespace velocity::game
