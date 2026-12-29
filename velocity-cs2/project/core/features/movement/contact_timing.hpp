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
		// Pick the earliest valid subtick inside the 2-unit ground snap band
		// [earliest, contact] so uncrouch+jump fires before ground impact and
		// avoids landing friction / sv_staminalandcost slowdown.
		const float quantized=std::max(1.f/64.f,std::ceil(earliest*64.f)/64.f);
		if (quantized<=contact && quantized<1.f) return quantized;
		for (int candidate=1;candidate<=16;++candidate) {
			const float when=candidate==16 ? 63.f/64.f : candidate/16.f;
			if (when>=earliest && when<=contact) return when;
		}
		return std::nullopt;
	}
}
