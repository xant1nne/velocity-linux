
// ================================================================================
// Эксклюзив от @imguisource_bot
// Канал: @ImGui_Source_FIXNEY (ImGui Source)
// Резерв: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <algorithm>
#include <cmath>
#include <utilities/math/math.hpp>

namespace features::combat {
	inline bool finite_vector( const math::vector3& v )
	{
		return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
	}
	inline bool valid_capsule_ray( const math::vector3& origin, const math::vector3& direction,
		const math::vector3& a, const math::vector3& b, float radius )
	{
		return finite_vector( origin ) && finite_vector( direction ) && finite_vector( a ) && finite_vector( b ) &&
			std::isfinite( radius ) && radius > 0.f;
	}
	inline bool maximum_accuracy( bool grounded, bool crouched, bool sniper, bool scoped,
		float speed, float max_speed, float inaccuracy, float jump_apex, float penalty )
	{
		if ( !std::isfinite( speed ) || !std::isfinite( max_speed ) || !std::isfinite( inaccuracy ) ||
			speed < 0.f || max_speed <= 0.f || inaccuracy < 0.f ) return false;
		if ( grounded )
		{
			if ( !sniper ) return speed <= max_speed * .34f;
			if ( !scoped ) return false;
			if ( crouched ) return std::floor( inaccuracy * 300.f ) / 300.f < inaccuracy;
			return speed <= .1f && std::floor( inaccuracy * 170.f ) / 170.f < inaccuracy;
		}
		return std::isfinite( jump_apex ) && std::isfinite( penalty ) && jump_apex >= 0.f && penalty >= 0.f &&
			inaccuracy <= penalty + jump_apex + .001f;
	}
	inline int stop_ticks( float speed, float max_speed, float surface_friction, float friction,
		float stop_speed, float acceleration, bool scoped, float max_move_speed )
	{
		if ( !std::isfinite( speed ) || !std::isfinite( max_speed ) || !std::isfinite( surface_friction ) ||
			 !std::isfinite( friction ) || !std::isfinite( stop_speed ) || !std::isfinite( acceleration ) ||
			 !std::isfinite( max_move_speed ) || speed < 0.f || max_speed <= 0.f || surface_friction < 0.f ||
			 friction < 0.f || stop_speed < 0.f || acceleration < 0.f ) return 0;
		int ticks = 0;
		while ( speed > max_speed * .34f && ticks < 15 )
		{
			auto next = std::max( speed - friction * surface_friction * std::max( speed, stop_speed ) / 64.f, 0.f );
			auto accel = acceleration;
			if ( scoped )
			{
				const auto scoped_max = std::max( 250.f, max_move_speed ) * std::min( 1.f, max_speed / 250.f ) * .52f;
				if ( next > scoped_max - 5.f )
					accel *= std::clamp( 1.f - std::max( 0.f, next - ( scoped_max - 5.f ) ) / 5.f, 0.f, 1.f );
			}
			next = std::max( next - std::min( accel * max_speed * surface_friction / 64.f, next ), 0.f );
			speed = next;
			++ticks;
		}
		return ticks;
	}
}
