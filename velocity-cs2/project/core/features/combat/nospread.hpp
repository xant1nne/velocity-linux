#pragma once
#include <core/features/combat/shot_angles.hpp>
#include <utilities/math/math.hpp>
#include <cmath>
#include <cstdint>
#include <optional>

namespace features::combat {
	template<class Seed, class Spread>
	std::optional<math::vector3> invert_spread( const math::vector3& aim, int tick, Seed seed_for, Spread spread_for, const std::optional<math::vector3>& punch = {} )
	{
		if ( tick <= 0 || !std::isfinite( aim.x ) || !std::isfinite( aim.y ) || !std::isfinite( aim.z ) ) return {};
		math::vector3 desired{};
		math::helpers::angle_vectors_left(aim, &desired);
		const auto accepts = [&](const math::vector3& candidate, std::uint32_t seed, const math::vector2& spread) {
			auto bullet = candidate;
			if ( punch )
			{
				const auto wire = make_shot_angles(candidate, *punch);
				if ( !wire ) return false;
				bullet = wire->bullet;
			}
			if ( seed_for(bullet, tick) != seed ) return false;
			math::vector3 forward{}, left{}, up{};
			math::helpers::angle_vectors_left(bullet, &forward, &left, &up);
			const auto ray = (forward + left * spread.x + up * spread.y).normalized();
			// Require the emitted first pellet to point at the intended ray,
			// with a small tolerance for the float angle round trip.
			return (ray - desired).length_sqr() <= 1.0e-10f;
		};
		for ( int i = 0; i < 720; ++i )
		{
			const auto seed = seed_for( math::vector3{ float( i ) * .5f, aim.y, 0.f }, tick );
			if ( !seed ) return {};
			const auto spread = spread_for( *seed );
			if ( !spread || !std::isfinite( spread->x ) || !std::isfinite( spread->y ) ) return {};
			auto corrected = aim;
			corrected.x += math::helpers::rad_to_deg( std::atan( std::hypot( spread->x, spread->y ) ) );
			corrected.z = -math::helpers::rad_to_deg( std::atan2( spread->x, spread->y ) );
			if ( corrected.x >= -89.f && corrected.x <= 89.f && accepts(corrected, *seed, *spread) ) return corrected;
			// The opposite pitch and a half-turn of roll produce the same
			// compensated direction, but can land in another seed bucket.
			corrected.x = aim.x - math::helpers::rad_to_deg( std::atan( std::hypot( spread->x, spread->y ) ) );
			corrected.z = std::remainder( corrected.z + 180.f, 360.f );
			if ( corrected.x >= -89.f && corrected.x <= 89.f && accepts(corrected, *seed, *spread) ) return corrected;
		}
		// A fixed yaw does not always have a seed-consistent solution. Try
		// neighboring half-degree seed buckets and solve pitch and roll so the
		// resulting spread direction still points exactly at the target.
		constexpr double radians = 0.01745329251994329577;
		constexpr double degrees = 57.295779513082320876;
		const double target_pitch = aim.x * radians;
		const double base_bucket = std::floor( double( aim.y ) * 2.0 );
		for ( int distance = 1; distance <= 2; ++distance )
		for ( const int side : { -1, 1 } )
		{
			const double edge = ( base_bucket + ( side > 0 ? distance : 1 - distance ) ) * .5;
			const float yaw = float( std::remainder( edge + side * .0001, 360.0 ) );
			const double delta = std::remainder( double( yaw ) - aim.y, 360.0 ) * radians;
			const double a = std::cos( target_pitch ) * std::cos( delta );
			const double b = std::sin( target_pitch );
			const double radius = std::hypot( a, b );
			for ( int i = 0; i < 720; ++i )
			{
				const auto seed = seed_for( math::vector3{ float( i ) * .5f, yaw, 0.f }, tick );
				if ( !seed ) return {};
				const auto spread = spread_for( *seed );
				if ( !spread || !std::isfinite( spread->x ) || !std::isfinite( spread->y ) ) return {};
				const double sx = spread->x, sy = spread->y, size = std::hypot( sx, sy );
				if ( size < 1e-7 || radius <= 0.0 ) continue;
				const double scale = std::hypot( 1.0, size );
				const double cosine = 1.0 / ( scale * radius );
				if ( cosine > 1.0 ) continue;
				const double center = std::atan2( b, a ), angle = std::acos( cosine );
				for ( const int direction : { -1, 1 } )
				{
					const double pitch = center + direction * angle;
					if ( pitch < -89.0 * radians || pitch > 89.0 * radians ) continue;
					const double left = std::cos( target_pitch ) * std::sin( delta ) * scale;
					const double up = ( std::sin( pitch ) * a - std::cos( pitch ) * b ) * scale;
					const float roll = float( std::atan2( sy * left - sx * up, sx * left + sy * up ) * degrees );
					const math::vector3 corrected{ float( pitch * degrees ), yaw, roll };
					if ( accepts(corrected, *seed, *spread) ) return corrected;
				}
			}
		}
		return {};
	}
}
