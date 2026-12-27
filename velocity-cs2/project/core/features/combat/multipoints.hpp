#pragma once
#include <core/features/combat/shot_geometry.hpp>
#include <core/systems/hitboxes.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace features::combat {
	// World coordinates, Z up; bone_rot transforms hitbox-local coordinates into world space.
	// Spread inputs are the native ray's lateral coefficients, not angles in radians.
	inline std::vector<math::vector3> hitbox_multipoints( const velocity::game::hitbox_entry& hitbox,
		const math::vector3& center, const math::quaternion& bone_rot, float pointscale,
		const math::vector3& shoot_pos, float inaccuracy, float spread, bool dynamic_pointscale )
	{
		std::vector<math::vector3> out;

		if (!std::isfinite(pointscale) || !std::isfinite(inaccuracy) || inaccuracy<0.f ||
			!std::isfinite(spread) || spread<0.f || !finite_vector(center) || !finite_vector(shoot_pos) ||
			!finite_vector(hitbox.mins) || !finite_vector(hitbox.maxs) || !std::isfinite(hitbox.radius) ||
			hitbox.mins.x>hitbox.maxs.x || hitbox.mins.y>hitbox.maxs.y || hitbox.mins.z>hitbox.maxs.z ||
			!std::isfinite(bone_rot.x) || !std::isfinite(bone_rot.y) || !std::isfinite(bone_rot.z) || !std::isfinite(bone_rot.w)) return out;
		constexpr float max_safe_scale=.98f;
		auto scale=std::clamp(pointscale/100.f,0.f,max_safe_scale);
		if ( scale <= 0.01f )
		{
			return out;
		}

		const auto hb_mid = ( hitbox.mins + hitbox.maxs ) * 0.5f;
		const auto capsule_a = center + bone_rot.rotate_vector( hitbox.mins - hb_mid );
		const auto capsule_b = center + bone_rot.rotate_vector( hitbox.maxs - hb_mid );

		const float safe_radius=hitbox.radius>.001f ? hitbox.radius : 0.f;

		if ( dynamic_pointscale && safe_radius > 0.001f )
		{
			const auto cone = std::max( inaccuracy + spread, 0.0f );
			const auto cone_radius = cone * ( center - shoot_pos ).length( );
			const auto automatic_scale = std::clamp( 1.f - cone_radius / safe_radius, 0.0f, max_safe_scale );
			scale = std::min( scale, automatic_scale );

			if ( scale <= 0.02f )
			{
				return out;
			}
		}

		const auto shoot_dir = ( center - shoot_pos ).normalized( );
		const auto ang = math::helpers::vector_to_angle( shoot_dir );

		math::vector3 left{ }, up{ };
		math::helpers::angle_vectors_left( ang, nullptr, &left, &up );
		const auto right = math::vector3{ -left.x, -left.y, -left.z };

		const auto surface_point = [ & ]( const math::vector3& direction ) -> math::vector3 {
			const auto dir = direction.normalized( );

			if ( safe_radius > 0.001f )
			{
				const auto reach = ( capsule_b - capsule_a ).length( ) + safe_radius * 2.0f + 1.0f;
				const auto origin = center + dir * reach;
				const auto delta = dir * ( reach * -2.0f );
				auto fraction{ 1.0f };

				if ( segment_capsule( origin, delta, capsule_a, capsule_b, safe_radius, fraction ) )
				{
					return origin + delta * fraction;
				}
			}
			else
			{
				auto inverse = bone_rot;
				inverse.x = -inverse.x;
				inverse.y = -inverse.y;
				inverse.z = -inverse.z;
				const auto local_dir = inverse.rotate_vector( dir );
				const auto extents = ( hitbox.maxs - hitbox.mins ) * 0.5f;
				auto distance = 8192.0f;

				if ( std::fabs( local_dir.x ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.x / local_dir.x ) );
				if ( std::fabs( local_dir.y ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.y / local_dir.y ) );
				if ( std::fabs( local_dir.z ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.z / local_dir.z ) );

				if ( distance < 8192.0f )
				{
					return center + dir * distance;
				}
			}

			return center;
		};

		const auto scaled_point = [ & ]( const math::vector3& point, float s ) {
			return center + ( point - center ) * s;
		};
		const auto scaled_surface = [ & ]( const math::vector3& direction, float s ) {
			return scaled_point( surface_point( direction ), s );
		};

		switch ( hitbox.index )
		{
		case 0:
			out.reserve( 9 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			out.push_back( scaled_surface( up, scale ) );
			out.push_back( scaled_surface( -up, scale ) );
			out.push_back( scaled_surface( (right + up).normalized(), scale ) );
			out.push_back( scaled_surface( (-right + up).normalized(), scale ) );
			out.push_back( scaled_surface( (right - up).normalized(), scale ) );
			out.push_back( scaled_surface( (-right - up).normalized(), scale ) );
			// surface_point starts on the side selected by direction; negate for the near face.
			out.push_back( scaled_surface( -shoot_dir, scale ) );
			break;
		case 2: case 3:
		case 4: case 5: case 6:
			out.reserve( hitbox.index == 6 ? 5 : 4 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			out.push_back( scaled_surface( up, scale ) );
			out.push_back( scaled_surface( -up, scale ) );
			if ( hitbox.index == 6 ) out.push_back( scaled_surface( -shoot_dir, scale ) );
			break;
		case 7: case 8: case 9: case 10: case 11: case 12:
			out.reserve( 2 );
			out.push_back( scaled_point( capsule_a, scale ) );
			out.push_back( scaled_point( capsule_b, scale ) );
			break;
		case 13: case 14: case 15: case 16: case 17: case 18:
			out.reserve( 1 );
			out.push_back( scaled_point( capsule_b, scale ) );
			break;
		default:
			out.reserve( 2 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			break;
		}

		return out;
	}
}
