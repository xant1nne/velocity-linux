#pragma once
#include <array>

namespace features::world::atmosphere {

	enum id : int {
		off = 0,
		real_night,
		neon,
		blood_moon,
		summer_night,
		k_count
	};

	inline constexpr std::array<const char*, k_count> names{
		"off",
		"real night",
		"neon",
		"blood moon",
		"summer night"
	};

	void apply( int preset );

} // namespace features::world::atmosphere
