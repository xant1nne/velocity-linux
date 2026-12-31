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

	struct ray_segment {
		double ox{}, oy{}, oz{};
		double dx{}, dy{}, dz{};
		double inv_dx{}, inv_dy{}, inv_dz{};
		double length_sq{};
		bool zero_x{}, zero_y{}, zero_z{};
		bool valid{};
		ray_segment() = default;
		ray_segment( const math::vector3& origin, const math::vector3& delta )
			: ox( origin.x ), oy( origin.y ), oz( origin.z ),
			  dx( delta.x ), dy( delta.y ), dz( delta.z )
		{
			valid = finite_vector( origin ) && finite_vector( delta );
			if ( !valid ) return;
			length_sq = dx * dx + dy * dy + dz * dz;
			zero_x = ( dx == 0.0 );
			zero_y = ( dy == 0.0 );
			zero_z = ( dz == 0.0 );
			inv_dx = zero_x ? 0.0 : ( 1.0 / dx );
			inv_dy = zero_y ? 0.0 : ( 1.0 / dy );
			inv_dz = zero_z ? 0.0 : ( 1.0 / dz );
		}
	};

	inline bool segment_box_fast( const ray_segment& ray, const math::vector3& mins, const math::vector3& maxs,
		double max_t, float& fraction )
	{
		if ( !ray.valid || !finite_vector( mins ) || !finite_vector( maxs ) ||
			 mins.x > maxs.x || mins.y > maxs.y || mins.z > maxs.z ) return false;
		double enter = 0.0, leave = std::min( 1.0, max_t );
		if ( ray.zero_x ) {
			if ( ray.ox < mins.x || ray.ox > maxs.x ) return false;
		} else {
			double t0 = ( double( mins.x ) - ray.ox ) * ray.inv_dx;
			double t1 = ( double( maxs.x ) - ray.ox ) * ray.inv_dx;
			if ( t0 > t1 ) std::swap( t0, t1 );
			if ( t0 > enter ) enter = t0;
			if ( t1 < leave ) leave = t1;
			if ( enter > leave ) return false;
		}
		if ( ray.zero_y ) {
			if ( ray.oy < mins.y || ray.oy > maxs.y ) return false;
		} else {
			double t0 = ( double( mins.y ) - ray.oy ) * ray.inv_dy;
			double t1 = ( double( maxs.y ) - ray.oy ) * ray.inv_dy;
			if ( t0 > t1 ) std::swap( t0, t1 );
			if ( t0 > enter ) enter = t0;
			if ( t1 < leave ) leave = t1;
			if ( enter > leave ) return false;
		}
		if ( ray.zero_z ) {
			if ( ray.oz < mins.z || ray.oz > maxs.z ) return false;
		} else {
			double t0 = ( double( mins.z ) - ray.oz ) * ray.inv_dz;
			double t1 = ( double( maxs.z ) - ray.oz ) * ray.inv_dz;
			if ( t0 > t1 ) std::swap( t0, t1 );
			if ( t0 > enter ) enter = t0;
			if ( t1 < leave ) leave = t1;
			if ( enter > leave ) return false;
		}
		fraction = float( enter );
		return true;
	}

	inline bool segment_capsule_fast( const ray_segment& ray, const math::vector3& a, const math::vector3& b,
		const math::vector3& axis, double axis_sq, double inv_axis_sq, double radius_sq, double max_t, float& fraction )
	{
		if ( !ray.valid || !finite_vector( a ) || !finite_vector( b ) || radius_sq <= 0.0 ) return false;
		const double off_x = ray.ox - double( a.x );
		const double off_y = ray.oy - double( a.y );
		const double off_z = ray.oz - double( a.z );
		const double ax = double( axis.x ), ay = double( axis.y ), az = double( axis.z );
		const double start_dot = ax * off_x + ay * off_y + az * off_z;
		const double projection = axis_sq > 0.0 ? std::clamp( start_dot * inv_axis_sq, 0.0, 1.0 ) : 0.0;
		const double cx = off_x - ax * projection;
		const double cy = off_y - ay * projection;
		const double cz = off_z - az * projection;
		if ( cx * cx + cy * cy + cz * cz <= radius_sq ) { fraction = 0.f; return true; }
		if ( ray.length_sq <= 0.0 ) return false;

		double best = std::min( 1.0, max_t );
		bool hit = false;
		const double off_sq = off_x * off_x + off_y * off_y + off_z * off_z;
		const double delta_off = ray.dx * off_x + ray.dy * off_y + ray.dz * off_z;

		// Since the ray starts strictly outside the convex capsule, the entry point
		// into the cylinder or either endpoint sphere is always the smaller root t0.
		if ( axis_sq > 1e-12 ) {
			const double along = ax * ray.dx + ay * ray.dy + az * ray.dz;
			const double aa = ray.length_sq - along * along * inv_axis_sq;
			if ( aa > 0.0 ) {
				const double half_b = delta_off - along * start_dot * inv_axis_sq;
				const double cc = off_sq - start_dot * start_dot * inv_axis_sq - radius_sq;
				const double disc = half_b * half_b - aa * cc;
				if ( disc >= 0.0 ) {
					const double t0 = ( -half_b - std::sqrt( disc ) ) / aa;
					if ( t0 >= 0.0 && t0 <= best ) {
						const double height = start_dot + t0 * along;
						if ( height >= 0.0 && height <= axis_sq ) { best = t0; hit = true; }
					}
				}
			}
		}
		// Endpoint sphere A
		{
			const double cc = off_sq - radius_sq;
			const double disc = delta_off * delta_off - ray.length_sq * cc;
			if ( disc >= 0.0 ) {
				const double t0 = ( -delta_off - std::sqrt( disc ) ) / ray.length_sq;
				if ( t0 >= 0.0 && t0 <= best ) { best = t0; hit = true; }
			}
		}
		// Endpoint sphere B (skip for pure spheres where a == b)
		if ( axis_sq > 1e-12 ) {
			const double rx = ray.ox - double( b.x );
			const double ry = ray.oy - double( b.y );
			const double rz = ray.oz - double( b.z );
			const double half_b = rx * ray.dx + ry * ray.dy + rz * ray.dz;
			const double cc = rx * rx + ry * ry + rz * rz - radius_sq;
			const double disc = half_b * half_b - ray.length_sq * cc;
			if ( disc >= 0.0 ) {
				const double t0 = ( -half_b - std::sqrt( disc ) ) / ray.length_sq;
				if ( t0 >= 0.0 && t0 <= best ) { best = t0; hit = true; }
			}
		}
		if ( hit ) fraction = float( best );
		return hit;
	}

	struct hitbox_geometry {
		math::vector3 start{}, end{}, position{}, mins{}, maxs{};
		math::quaternion inverse{};
		float radius{};
		int index{-1};
		math::vector3 bounds_min{}, bounds_max{};
		bool has_bounds{};
		math::vector3 axis{};
		double axis_sq{}, inv_axis_sq{}, radius_sq{};
		void finalize() {
			axis = end - start;
			axis_sq = double( axis.x ) * axis.x + double( axis.y ) * axis.y + double( axis.z ) * axis.z;
			inv_axis_sq = axis_sq > 0.0 ? ( 1.0 / axis_sq ) : 0.0;
			radius_sq = double( radius ) * radius;
		}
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
		[[nodiscard]] bool intersect_fast(const ray_segment& ray, double max_t, float& fraction) const {
			float entry = 1.f;
			if (has_bounds && !segment_box_fast(ray, bounds_min, bounds_max, max_t, entry)) return false;
			if (radius > .001f) return segment_capsule_fast(ray, start, end, axis, axis_sq, inv_axis_sq, radius_sq, max_t, fraction);
			const math::vector3 orig{ float( ray.ox ), float( ray.oy ), float( ray.oz ) };
			const math::vector3 delt{ float( ray.dx ), float( ray.dy ), float( ray.dz ) };
			return segment_box(inverse.rotate_vector(orig - position), inverse.rotate_vector(delt), mins, maxs, fraction) &&
				double( fraction ) <= max_t;
		}
	};
}
