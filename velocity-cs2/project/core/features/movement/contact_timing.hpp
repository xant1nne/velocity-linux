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
		if (!std::isfinite(earliest) || !std::isfinite(contact) || earliest<0.f || contact<earliest || earliest>=1.f) return {};
		// Place uncrouch+jump early inside the 2-unit ground snap band (~30% from
		// earliest toward contact) so the jump feels snappy while keeping solid margin
		// from both the 2.0u upper snap edge and the 0.0u floor uncrouch-block trace.
		constexpr float step = 1.f / 64.f;
		const float upper = contact > 1.f ? (63.f / 64.f) : std::min(63.f / 64.f, contact);
		const float strict_limit = contact > 1.f ? (63.f / 64.f) : std::max(0.f, contact - 1.e-4f);
		const float band = std::max(0.f, strict_limit - earliest);
		const float preferred = earliest + band * 0.30f;
		float candidate = std::ceil(preferred * 64.f) * step;
		if (candidate > strict_limit) candidate = std::floor(strict_limit * 64.f) * step;
		if (candidate >= earliest && candidate > 0.f && candidate <= upper) return candidate;
		// Fallback: earliest 1/64 point inside [earliest, upper].
		const float quantized = std::max(step, std::ceil(earliest * 64.f) * step);
		if (quantized <= upper && quantized < 1.f) return quantized;
		// Already within 2u of ground and landing in < 1/64 tick: trigger immediately.
		if (earliest == 0.f && contact > 0.f) return 0.f;
		return std::nullopt;
	}
}
