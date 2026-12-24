
// ================================================================================
// Telegram: @imguisource_bot | Join ImGui Source (t.me/ImGui_Source_FIXNEY) & shit src 🧨 (t.me/il2cpp_src)
// ================================================================================

#pragma once
#include <core/features/esp/visuals.hpp>
#include <core/systems/hitboxes.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>

namespace features::misc {
	struct shot_geometry {
		math::vector3 eye{}, target{}, velocity{};
		velocity::game::hitbox_set hitboxes{};
		std::array<velocity::game::bone_data, 128> bones{};
		int count{}, expected_hitbox{ -1 };
		float spread_tangent{ -1.f };
		bool extrapolated{}, backtrack{}, forced{}, valid{}, prediction_error{};
	};

 inline float ray_hitbox_distance( const shot_geometry& shot, const math::vector3& direction ) {
  auto best = std::numeric_limits<float>::infinity();
  for ( const auto& box : shot.hitboxes ) {
   if (box.bone < 0 || box.bone >= shot.count) continue;
   auto bone = shot.bones[box.bone];
   if (box.translation_only) bone.rotation = {};
   float distance = std::numeric_limits<float>::infinity();
   if (box.radius > .001f) {
    const auto a = bone.rotation.rotate_vector(box.mins) + bone.position;
    const auto b = bone.rotation.rotate_vector(box.maxs) + bone.position;
    const auto segment = b-a, to_a = a-shot.eye;
    const auto projected_segment = segment-direction*segment.dot(direction);
    const auto projected_a = to_a-direction*to_a.dot(direction);
    const auto denom = projected_segment.length_sqr();
    auto t = denom > 1e-6f ? std::clamp(-projected_a.dot(projected_segment)/denom,0.f,1.f) : 0.f;
    auto point = a+segment*t;
    auto along = (point-shot.eye).dot(direction);
    if (along < 0.f) {
     const auto size = segment.length_sqr();
     t = size > 1e-6f ? std::clamp((shot.eye-a).dot(segment)/size,0.f,1.f) : 0.f;
     point = a+segment*t; along = 0.f;
    }
    distance = (point-(shot.eye+direction*along)).length()-box.radius;
   } else {
    auto inverse = bone.rotation; inverse.x=-inverse.x; inverse.y=-inverse.y; inverse.z=-inverse.z;
    const auto origin=inverse.rotate_vector(shot.eye-bone.position), dir=inverse.rotate_vector(direction);
    float enter=0.f, leave=std::numeric_limits<float>::infinity();
    const auto axis=[&](float o,float d,float lo,float hi) {
     if (std::abs(d)<1e-8f) return o>=lo && o<=hi;
     auto x=(lo-o)/d,y=(hi-o)/d;if(x>y)std::swap(x,y);
     enter=std::max(enter,x);leave=std::min(leave,y);return enter<=leave;
    };
    if (axis(origin.x,dir.x,box.mins.x,box.maxs.x) && axis(origin.y,dir.y,box.mins.y,box.maxs.y) && axis(origin.z,dir.z,box.mins.z,box.maxs.z)) distance=0.f;
    else {
     const auto center=(box.mins+box.maxs)*.5f, extents=(box.maxs-box.mins)*.5f;
     const auto delta=center-origin; const auto along=std::max(delta.dot(dir),0.f);
     distance=std::max((delta-dir*along).length()-extents.length(),0.f);
    }
   }
   if (std::isfinite(distance)) best=std::min(best,distance);
  }
  return best;
 }

	inline const char* classify_shot( const shot_geometry& shot, const math::vector3& impact, float farthest_impact = -1.f )
	{
		if ( !shot.valid || shot.count <= 0 || shot.hitboxes.count <= 0 ) return "unknown";
		if ( shot.forced ) return "forced";
		if ( shot.prediction_error ) return "prediction error";

		const auto target = shot.target - shot.eye;
		const auto ray = impact - shot.eye;
		const auto target_distance = target.length( );
		const auto impact_distance = ray.length( );
		if ( !std::isfinite( target_distance ) || !std::isfinite( impact_distance ) || target_distance < 1.f || impact_distance < .1f ) return "unknown";

		const auto travelled = std::isfinite( farthest_impact ) ? std::max( farthest_impact, impact_distance ) : impact_distance;
		const auto ideal = target / target_distance;
		const auto direction = ray / impact_distance;
		const auto ideal_distance = ray_hitbox_distance( shot, ideal );
		const auto hitbox_distance = ray_hitbox_distance( shot, direction );
		if ( !std::isfinite( ideal_distance ) || !std::isfinite( hitbox_distance ) || ideal_distance > 1.f ) return "unknown";

		if ( travelled < target_distance * .85f ) return hitbox_distance <= 1.f ? "occlusion" : "unknown";
		if ( hitbox_distance > 1.f )
		{
			const auto forward = ray.dot( ideal );
			const auto lateral = ( ray - ideal * forward ).length( );
			if ( std::isfinite( shot.spread_tangent ) && shot.spread_tangent >= 0.f && forward > 0.f &&
				 lateral <= forward * shot.spread_tangent ) return "spread";
			return "unknown";
		}

		if ( travelled > target_distance * 1.05f )
		{
			if ( shot.extrapolated ) return "predicted pose, cause unknown";
			if ( shot.backtrack ) return "backtrack";
		}

		return "unknown";
	}
}
