#pragma once
#include <algorithm>
#include <cmath>
#include <optional>

namespace features::movement {
	inline std::optional<float> falling_time(float drop,float vertical_speed,float gravity) {
		if (!std::isfinite(drop) || !std::isfinite(vertical_speed) || !std::isfinite(gravity) ||
			drop<0.f || vertical_speed>=0.f || gravity<0.f) return {};
		const double speed=-double(vertical_speed);
		const double denominator=std::sqrt(speed*speed+2.*gravity*drop)+speed;
		return float(2.*drop/denominator);
	}
	inline std::optional<float> jumpbug_release_fraction(float earliest,float contact) {
		if (!std::isfinite(earliest) || !std::isfinite(contact) || earliest<0.f || contact<earliest || contact>1.f) return {};
		// Supplied dump, controller 0x2d21f0: 63/64, then 15/16 ... 1/16.
		for (int candidate=16;candidate>0;--candidate) {
			const float when=candidate==16 ? 63.f/64.f : candidate/16.f;
			if (when>=earliest && when<=contact) return when;
		}
		// Retain a finer window when the trace-based landing lies between
		// coarse candidates; this is an adaptation, not a SimState port.
		const float when=std::max(1.f/64.f,std::ceil(earliest*64.f)/64.f);
		return when<=contact && when<1.f ? std::optional{when} : std::nullopt;
	}
}
