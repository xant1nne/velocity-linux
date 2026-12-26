#pragma once
#include <utilities/math/math.hpp>
#include <array>

namespace velocity::game {
	struct spread_pattern {
		static constexpr int capacity = 32;
		std::array<math::vector2, capacity> offsets{};
		int count{};
	};
}
