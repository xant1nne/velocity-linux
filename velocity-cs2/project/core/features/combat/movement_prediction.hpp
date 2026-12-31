#pragma once
#include <core/features/combat/accuracy.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>

namespace features::combat {
	inline bool valid_prediction_hull( const math::vector3& mins, const math::vector3& maxs )
	{
		return finite_vector(mins) && finite_vector(maxs) && mins.x<maxs.x && mins.y<maxs.y && mins.z<maxs.z;
	}
	inline bool primary_ready( int command_tick, int next_tick, int local_tick, int last_tick,
		float now, float last_time, std::optional<float> cycle )
	{
		if (command_tick <= 0 || next_tick < 0 || local_tick <= 0 || !std::isfinite(now) || !std::isfinite(last_time)) return false;
		if (command_tick < next_tick || std::int64_t(local_tick)-last_tick < 2) return false;
		if (last_time >= 0.f && cycle) {
			if (!std::isfinite(*cycle) || *cycle <= 0.f) return false;
			if (double(now)-last_time < *cycle) return false;
		}
		return true;
	}
}
