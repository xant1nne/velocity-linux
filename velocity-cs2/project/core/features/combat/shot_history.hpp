#pragma once
#include <cmath>
#include <limits>
#include <initializer_list>
#include <optional>

namespace features::combat {
	struct record_time {
		int tick{};
		float fraction{};
	};
	inline std::optional<record_time> split_record_time( float simulation_time, float interval )
	{
		if ( !std::isfinite(simulation_time) || simulation_time <= 0.f ||
			!std::isfinite(interval) || interval <= 0.f ) return {};
		const double ticks = double(simulation_time) / interval;
		if ( ticks < 0. || ticks >= double(std::numeric_limits<int>::max()) - 1. ) return {};
		const int tick = int(std::floor(ticks));
		const float fraction = float(ticks - tick);
		return fraction < 1.f ? record_time{tick, fraction} : record_time{tick + 1, 0.f};
	}
	// Stamp target render time while preserving the shooter's player clock.
	template<class Entry>
	void write_record_time( Entry& entry, const record_time& time )
	{
		entry.set_render_tick_count(time.tick + 1);
		entry.set_render_tick_fraction(0.f);
		for ( auto* interp : {entry.has_sv_interp0() ? entry.mutable_sv_interp0() : nullptr,
			entry.has_sv_interp1() ? entry.mutable_sv_interp1() : nullptr} ) {
			if ( !interp ) continue;
			interp->set_src_tick(-1);
			interp->set_dst_tick(-1);
			interp->set_frac(0.f);
		}
		if ( entry.has_cl_interp() && entry.mutable_cl_interp() ) entry.mutable_cl_interp()->set_frac(0.f);
	}
}
