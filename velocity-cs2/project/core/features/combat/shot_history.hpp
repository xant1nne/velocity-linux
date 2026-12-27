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
	inline std::optional<record_time> tick_add( const std::optional<record_time>& base, int dt, float df = 0.f )
	{
		if ( !base ) return {};
		const double total = double( base->tick ) + double( dt ) + double( base->fraction ) + double( df );
		if ( total < 0. || total >= double( std::numeric_limits<int>::max() ) - 1. ) return {};
		const int tick = int( std::floor( total ) );
		const float fraction = float( total - tick );
		return fraction < 1.f ? record_time{ tick, fraction } : record_time{ tick + 1, 0.f };
	}
	// The engine reads the selected historical tick from render_tick_count and
	// disables server-side entity interpolation on the stamped history entries;
	// a fractional render tick or a src/dst interpolation pair re-introduces a
	// pose blended away from the recorded hitbox skeleton. When the shot was
	// scanned from an interpolated shoot position, the player clock must be
	// advanced by the same lerp offset so the server derives the same shot tick
	// and spread seed that the scan and no-spread solver used.
	template<class Entry>
	void write_record_time( Entry& entry, const record_time& time, const std::optional<record_time>& player_time = {} )
	{
		entry.set_render_tick_count(time.tick + 1);
		entry.set_render_tick_fraction(0.f);
		if ( player_time ) {
			entry.set_player_tick_count(player_time->tick);
			entry.set_player_tick_fraction(player_time->fraction);
		}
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
