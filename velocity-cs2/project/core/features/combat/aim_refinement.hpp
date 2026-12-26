#pragma once
#include <core/features/combat/accuracy.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace features::combat {
	// Supplied dump: 0x17b500's 64-point disk. This is a spatial probe
	// pattern, not the engine RNG and not a hitchance distribution.
	inline const std::array<math::vector2,64>& refinement_disk() {
		static const auto points=[] {
			std::array<math::vector2,64> result{};
			const double turn=std::numbers::pi*(3.-std::sqrt(5.));
			for (std::size_t i=0;i<result.size();++i) {
				const double radius=std::sqrt(double(i+1)/result.size());
				result[i]={float(radius*std::cos(i*turn)),float(radius*std::sin(i*turn))};
			}
			return result;
		}();
		return points;
	}

	// 0x17f4c0: damage-capped successful-ray centroid, projected from the
	// shooting eye. Inputs are copied values; there is no native ABI here.
	class aim_ray_centroid {
		double x{}, y{}, z{}, weight{};
	public:
		bool add(const math::vector3& direction,float damage,float cap) {
			if (!finite_vector(direction) || !std::isfinite(damage) || damage<0.f ||
				!std::isfinite(cap) || cap<=0.f) return false;
			const auto length=direction.length();
			if (!std::isfinite(length) || length<.00001f) return false;
			const double w=std::min(damage,cap);
			x+=direction.x/length*w; y+=direction.y/length*w; z+=direction.z/length*w; weight+=w;
			return true;
		}
		[[nodiscard]] std::optional<math::vector3> project(const math::vector3& eye,const math::vector3& point) const {
			if (!finite_vector(eye) || !finite_vector(point) || weight<=0.) return {};
			const double dx=x/weight,dy=y/weight,dz=z/weight;
			const double along=(point.x-eye.x)*dx+(point.y-eye.y)*dy+(point.z-eye.z)*dz;
			if (!std::isfinite(along) || along<=0.) return {};
			const math::vector3 result{float(eye.x+dx*along),float(eye.y+dy*along),float(eye.z+dz*along)};
			return finite_vector(result) ? std::optional{result} : std::nullopt;
		}
	};

	// 0x145ca0: jump inaccuracy interpolates in sqrt(abs(vertical speed)),
	// using the actual jump impulse rather than a baked-in sqrt threshold.
	inline std::optional<float> jump_inaccuracy(float vertical_speed,float initial,float apex,float impulse) {
		if (!std::isfinite(vertical_speed) || !std::isfinite(initial) || !std::isfinite(apex) ||
			!std::isfinite(impulse) || initial<0.f || apex<0.f || impulse<=0.f) return {};
		const double root=std::sqrt(double(impulse));
		const double value=apex+(initial-apex)*(std::sqrt(std::abs(double(vertical_speed)))-root*.25)/(root*.75);
		const double bounded=std::clamp(value,0.,double(initial)*2.);
		return bounded<=std::numeric_limits<float>::max() ? std::optional{float(bounded)} : std::nullopt;
	}
}
