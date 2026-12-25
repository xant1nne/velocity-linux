#pragma once
#include <utilities/math/math.hpp>
#include <cstdint>

namespace velocity::game {
	void update_player_visibility( const math::vector3& camera, std::uint32_t viewer );
	[[nodiscard]] bool player_visible( std::uint32_t controller, std::uint32_t pawn, std::uint32_t viewer );
} // namespace velocity::game
