#pragma once
#include <core/features/combat/accuracy.hpp>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>

namespace features::combat {
	// World units, finite segments (origin + delta * t, 0 <= t <= 1).
	// Double intermediates avoid cancellation for small hitboxes on long rays.
	inline bool segment_capsule( const math::vector3& origin, const math::vector3& delta,
		const math::vector3& a, const math::vector3& b, float radius, float& fraction )
	{
		if ( !valid_capsule_ray( origin, delta, a, b, radius ) ) return false;
		const auto dot = []( const math::vector3& x, const math::vector3& y ) {
			return double(x.x)*y.x + double(x.y)*y.y + double(x.z)*y.z;
		};
		const auto axis = b - a, offset = origin - a;
		const double axis_sq = dot( axis, axis ), length_sq = dot( delta, delta );
		const double radius_sq = double(radius)*radius;
		const double projection = axis_sq > 0.0 ? std::clamp( dot( axis, offset ) / axis_sq, 0.0, 1.0 ) : 0.0;
		const double dx = double(offset.x) - axis.x*projection;
		const double dy = double(offset.y) - axis.y*projection;
		const double dz = double(offset.z) - axis.z*projection;
		if ( dx*dx + dy*dy + dz*dz <= radius_sq ) { fraction = 0.f; return true; }
		if ( length_sq <= 0.0 ) return false;
		double best = 1.0;
		bool hit = false;
		const auto roots = [&]( double aa, double half_b, double cc, auto accept ) {
			if ( aa <= 0.0 ) return;
			const double disc = half_b*half_b - aa*cc;
			if ( disc < 0.0 ) return;
			const double root = std::sqrt( disc );
			for ( double t : { (-half_b-root)/aa, (-half_b+root)/aa } )
				if ( t >= 0.0 && t <= best && accept( t ) ) { best = t; hit = true; }
		};
		if ( axis_sq > 0.0 ) {
			const double along = dot( axis, delta ), start = dot( axis, offset );
			roots( length_sq - along*along/axis_sq,
				dot( delta, offset ) - along*start/axis_sq,
				dot( offset, offset ) - start*start/axis_sq - radius_sq,
				[&]( double t ) { const double height = start + t*along; return height >= 0.0 && height <= axis_sq; } );
		}
		// Full endpoint spheres are contained in the capsule; the earliest
		// intersection with their union and the cylinder is its entry point.
		for ( const auto& center : { a, b } ) {
			const auto relative = origin - center;
			roots( length_sq, dot( relative, delta ), dot( relative, relative ) - radius_sq,
				[]( double ) { return true; } );
		}
		if ( hit ) fraction = float(best);
		return hit;
	}

	inline bool segment_box( const math::vector3& origin, const math::vector3& delta,
		const math::vector3& mins, const math::vector3& maxs, float& fraction )
	{
		if ( !finite_vector(origin) || !finite_vector(delta) || !finite_vector(mins) || !finite_vector(maxs) ||
			mins.x > maxs.x || mins.y > maxs.y || mins.z > maxs.z ) return false;
		double enter = 0.0, leave = 1.0;
		const auto axis = [&]( double position, double direction, double low, double high ) {
			if ( direction == 0.0 ) return position >= low && position <= high;
			double first = (low-position)/direction, last = (high-position)/direction;
			if ( first > last ) std::swap(first,last);
			enter = std::max(enter,first); leave = std::min(leave,last);
			return enter <= leave;
		};
		if ( !axis(origin.x,delta.x,mins.x,maxs.x) || !axis(origin.y,delta.y,mins.y,maxs.y) ||
			 !axis(origin.z,delta.z,mins.z,maxs.z) ) return false;
		fraction = float(enter);
		return true;
	}

	struct hitbox_geometry {
		math::vector3 start{}, end{}, position{}, mins{}, maxs{};
		math::quaternion inverse{};
		float radius{};
		int index{-1};
		math::vector3 bounds_min{}, bounds_max{};
		bool has_bounds{};
		[[nodiscard]] bool set_bounds(const math::vector3& low, const math::vector3& high) {
			has_bounds = false;
			if (!finite_vector(low) || !finite_vector(high) || low.x > high.x || low.y > high.y || low.z > high.z) return false;
			const auto rounding = 8.f * std::numeric_limits<float>::epsilon() *
				std::max({1.f, std::abs(low.x), std::abs(low.y), std::abs(low.z), std::abs(high.x), std::abs(high.y), std::abs(high.z)});
			const math::vector3 margin{rounding, rounding, rounding};
			bounds_min = low - margin;
			bounds_max = high + margin;
			has_bounds = finite_vector(bounds_min) && finite_vector(bounds_max);
			return has_bounds;
		}
		[[nodiscard]] bool intersect(const math::vector3& origin,const math::vector3& delta,float& fraction) const {
			float entry = 1.f;
			if (has_bounds && !segment_box(origin, delta, bounds_min, bounds_max, entry)) return false;
			if (radius>.001f) return segment_capsule(origin,delta,start,end,radius,fraction);
			return segment_box(inverse.rotate_vector(origin-position),inverse.rotate_vector(delta),mins,maxs,fraction);
		}
	};
}
