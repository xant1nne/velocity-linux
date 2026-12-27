#pragma once
#include <core/features/combat/accuracy.hpp>
#include <optional>
#include <cmath>

namespace features::combat {
	struct shot_angle_pair {
		math::vector3 history{}, base{}, bullet{};
		bool hidden{};
	};
	// The observed Linux shot-state path adds punch before deriving the spread seed/basis.
	inline std::optional<shot_angle_pair> make_shot_angles( const math::vector3& bullet, const math::vector3& punch )
	{
		if ( !finite_vector(bullet) || !finite_vector(punch) ) return {};
		shot_angle_pair out;
		out.history={bullet.x-punch.x, std::remainder(bullet.y-punch.y,360.f), std::remainder(bullet.z-punch.z,360.f)};
		if ( !finite_vector(out.history) || out.history.x < -89.f || out.history.x > 89.f ) return {};
		out.base=out.history;
		out.bullet={out.history.x+punch.x,out.history.y+punch.y,out.history.z+punch.z};
		return finite_vector(out.bullet) ? std::optional{out} : std::nullopt;
	}
	inline bool distinct_shot_pose( const math::vector3& base, const math::vector3& shot )
	{
		return std::abs(base.x-shot.x) > .0001f || std::abs(std::remainder(base.y-shot.y,360.f)) > .0001f;
	}
	template<class Angles>
	bool restore_shot_angles( Angles& base, Angles& history, const shot_angle_pair& expected )
	{
		const bool changed=base.x()!=expected.base.x || base.y()!=expected.base.y || base.z()!=expected.base.z ||
			history.x()!=expected.history.x || history.y()!=expected.history.y || history.z()!=expected.history.z;
		if ( changed ) {
			base.set_x(expected.base.x); base.set_y(expected.base.y); base.set_z(expected.base.z);
			history.set_x(expected.history.x); history.set_y(expected.history.y); history.set_z(expected.history.z);
		}
		return changed;
	}
}
