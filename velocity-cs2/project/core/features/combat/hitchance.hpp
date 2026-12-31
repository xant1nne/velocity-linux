#pragma once
#include <algorithm>

namespace features::combat::hitchance {
	// Supplied second-dump-audit-20261205: 185d40 dispatches 64 damage probes.
	inline constexpr int samples = 64;
	// Retain the existing Linux native seed cohort; donor probe generation is not established.
	inline constexpr int seed_stride = 4;
	constexpr int required_hits(int percent, int count = samples)
	{
		return (count * std::clamp(percent,0,100) + 99) / 100;
	}
	constexpr bool can_reach(int hits, int evaluated, int count, int required)
	{
		return hits + count - evaluated >= required;
	}
}
