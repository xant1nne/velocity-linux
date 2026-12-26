#pragma once
#include <algorithm>
#include <cmath>

namespace features::combat {
	inline int stalled_update_ticks( float now, float received, float interval, int maximum )
	{
		if ( !std::isfinite(now) || !std::isfinite(received) || !std::isfinite(interval) ||
			interval <= 0.f || maximum <= 0 || now < received ) return 0;
		const double ticks = (double(now) - received) / interval;
		// A longer stall cannot be represented by the configured horizon.
		// Clamping it would publish a pose that is still known to be stale.
		if ( ticks > double(maximum) + 1.0 ) return 0;
		return std::min( int(std::floor(ticks)), maximum );
	}
	inline int history_window_ticks( int ping_ms, float max_unlag, float interval, int configured_ticks )
	{
		if ( ping_ms < 0 || ping_ms > 10000 || !std::isfinite(max_unlag) || max_unlag <= 0.f ||
			!std::isfinite(interval) || interval <= 0.f || configured_ticks <= 0 ) return 1;
		const double available = double(max_unlag) - ping_ms * .0005 - interval;
		if ( available <= interval ) return 1;
		return int(std::min( std::floor(available/interval), double(configured_ticks) ));
	}
	inline bool stop_improves_shot( bool valid, float chance, float required )
	{
		return valid && std::isfinite(chance) && std::isfinite(required) && chance >= required;
	}
}
