#pragma once
#include <core/features/combat/shot_geometry.hpp>
#include <core/systems/hitboxes.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace features::combat {
	// World coordinates, Z up; bone_rot transforms hitbox-local coordinates into world space.
	// Spread inputs are the native ray's lateral coefficients, not angles in radians.
	// Analytical endpoint-silhouette offsets match tilted CS2 capsules (head crown/ears,
	// torso edges, foot undersides) without raycasting from center or emitting collinear rays.
	inline std::vector<math::vector3> hitbox_multipoints( const velocity::game::hitbox_entry& hitbox,
		const math::vector3& center, const math::quaternion& bone_rot, float pointscale,
		const math::vector3& shoot_pos, float inaccuracy, float spread, bool dynamic_pointscale,
		bool compact = false )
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

		const auto to_target = center - shoot_pos;
		const float dist = to_target.length( );
		if ( !std::isfinite( dist ) || dist <= 0.001f ) return out;
		const auto shoot_dir = to_target * ( 1.0f / dist );

		const float safe_radius = hitbox.radius > .001f ? hitbox.radius : 0.f;

		if ( dynamic_pointscale && safe_radius > 0.001f )
		{
			// Keep an inward safety margin proportional to the spread cone (~0.65 * cone)
			// so multipoints stay inside the hitbox at range instead of hanging on the edge.
			const float cone = std::max( inaccuracy + spread, 0.0f );
			const float cone_radius = cone * dist;
			const float margin_scale = std::clamp( 1.0f - ( cone_radius * 0.65f ) / safe_radius, 0.0f, max_safe_scale );
			scale = std::min( scale, margin_scale );

			if ( scale <= 0.08f )
			{
				return out;
			}
		}

		// Build orthonormal view basis (right, up) perpendicular to shoot_dir.
		math::vector3 right{ shoot_dir.y, -shoot_dir.x, 0.f };
		const float right_len_sq = right.x * right.x + right.y * right.y;
		if ( right_len_sq > 1e-6f )
		{
			const float inv = 1.0f / std::sqrt( right_len_sq );
			right.x *= inv;
			right.y *= inv;
		}
		else
		{
			right = { 1.f, 0.f, 0.f };
		}
		const math::vector3 up = right.cross( shoot_dir ).normalized( );

		if ( safe_radius > 0.001f )
		{
			const auto hb_mid = ( hitbox.mins + hitbox.maxs ) * 0.5f;
			const auto capsule_a = center + bone_rot.rotate_vector( hitbox.mins - hb_mid );
			const auto capsule_b = center + bone_rot.rotate_vector( hitbox.maxs - hb_mid );
			const auto cap_axis = capsule_b - capsule_a;

			const bool b_higher = cap_axis.dot( up ) >= 0.f;
			const auto& top_end = b_higher ? capsule_b : capsule_a;
			const auto& bot_end = b_higher ? capsule_a : capsule_b;

			const bool b_righter = cap_axis.dot( right ) >= 0.f;
			const auto& right_end = b_righter ? capsule_b : capsule_a;
			const auto& left_end = b_righter ? capsule_a : capsule_b;

			// Scale the FULL displacement from center (both capsule endpoint offset and radius)
			// by `scale` so low/dynamic pointscale reliably pulls points inward toward center
			// with guaranteed inward margin >= (1 - scale) * safe_radius.
			const auto scaled_silhouette = [ & ]( const math::vector3& endpoint, const math::vector3& offset ) {
				const auto surface = endpoint + offset;
				return center + ( surface - center ) * scale;
			};

			constexpr float k_inv_sqrt2 = 0.70710678f;

			switch ( hitbox.index )
			{
			case 0: // head: crown, ears, upper temples, chin
				out.reserve( compact ? 3 : 6 );
				out.push_back( scaled_silhouette( top_end, up * safe_radius ) );
				out.push_back( scaled_silhouette( right_end, right * safe_radius ) );
				out.push_back( scaled_silhouette( left_end, -right * safe_radius ) );
				if ( !compact )
				{
					out.push_back( scaled_silhouette( top_end, ( right + up ) * ( k_inv_sqrt2 * safe_radius ) ) );
					out.push_back( scaled_silhouette( top_end, ( up - right ) * ( k_inv_sqrt2 * safe_radius ) ) );
					out.push_back( scaled_silhouette( bot_end, -up * ( safe_radius * 0.7f ) ) );
				}
				break;
			case 6: // upper chest: widest lateral edges + upper shoulder/collarbone peek
				out.reserve( compact ? 2 : 3 );
				out.push_back( scaled_silhouette( right_end, right * safe_radius ) );
				out.push_back( scaled_silhouette( left_end, -right * safe_radius ) );
				if ( !compact ) out.push_back( scaled_silhouette( top_end, up * ( safe_radius * 0.85f ) ) );
				break;
			case 2: // pelvis / stomach / lower & mid chest: lateral silhouette edges only
			case 3: // (avoid downward pelvis crotch point that misses between legs)
			case 4:
			case 5:
				out.reserve( 2 );
				out.push_back( scaled_silhouette( right_end, right * safe_radius ) );
				out.push_back( scaled_silhouette( left_end, -right * safe_radius ) );
				break;
			case 11:
			case 12: // feet: lower edge for shooting under gaps/cover
				if ( !compact )
				{
					out.reserve( 1 );
					out.push_back( scaled_silhouette( bot_end, -up * ( safe_radius * 0.8f ) ) );
				}
				break;
			default:
				break;
			}
			return out;
		}

		// Analytical OBB fallback for non-capsule hitboxes (radius <= 0.001).
		auto inverse = bone_rot;
		inverse.x = -inverse.x;
		inverse.y = -inverse.y;
		inverse.z = -inverse.z;
		const auto extents = ( hitbox.maxs - hitbox.mins ) * 0.5f;
		const auto box_surface = [ & ]( const math::vector3& direction ) -> math::vector3 {
			const auto dir = direction.normalized( );
			const auto local_dir = inverse.rotate_vector( dir );
			auto distance = 8192.0f;
			if ( std::fabs( local_dir.x ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.x / local_dir.x ) );
			if ( std::fabs( local_dir.y ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.y / local_dir.y ) );
			if ( std::fabs( local_dir.z ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.z / local_dir.z ) );
			return distance < 8192.0f ? ( center + dir * ( distance * scale ) ) : center;
		};

		if ( hitbox.index == 0 || ( hitbox.index >= 2 && hitbox.index <= 6 ) )
		{
			out.reserve( hitbox.index == 0 && !compact ? 4 : 2 );
			out.push_back( box_surface( right ) );
			out.push_back( box_surface( -right ) );
			if ( hitbox.index == 0 && !compact )
			{
				out.push_back( box_surface( up ) );
				out.push_back( box_surface( -up ) );
			}
		}
		return out;
	}
}
