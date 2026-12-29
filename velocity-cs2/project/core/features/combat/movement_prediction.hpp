#pragma once
#include <core/features/combat/accuracy.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>

namespace features::combat {
	inline bool valid_prediction_hull( const math::vector3& mins, const math::vector3& maxs )
	{
		return finite_vector(mins) && finite_vector(maxs) && mins.x<maxs.x && mins.y<maxs.y && mins.z<maxs.z;
	}
	struct brake_result { float speed{}, input{}; };
	// Plaguecheat 0x53e632..0x53e6c4: scale weapon max speed by stamina penalty
	// (1 - stamina/100)^2 and duck factor lerp(1, 0.34, duck_amount).
	inline float effective_move_speed( float max_speed, float stamina, float duck_amount, bool crouching )
	{
		if ( !std::isfinite(max_speed) || max_speed <= 0.f ) return 0.f;
		float out = max_speed;
		if ( std::isfinite(stamina) && stamina > 0.f ) {
			const float factor = std::clamp(1.f - stamina / 100.f, 0.f, 1.f);
			out *= factor * factor;
		}
		if ( crouching && std::isfinite(duck_amount) && duck_amount > 0.f ) {
			const float d = std::clamp(duck_amount, 0.f, 1.f);
			out *= (0.34f * d + (1.f - d));
		}
		return out;
	}
	inline std::optional<brake_result> predict_air_brake( float speed, float max_speed,
		float acceleration, float surface, float interval )
	{
		for ( float value : {speed,max_speed,acceleration,surface,interval} )
			if ( !std::isfinite(value) || value < 0.f ) return {};
		if ( max_speed <= 0.f || interval <= 0.f ) return {};
		const float maximum=acceleration*max_speed*surface*interval;
		if ( !std::isfinite(maximum) ) return {};
		const float input=maximum > 0.f ? std::clamp(speed/maximum,0.f,1.f) : 0.f;
		return brake_result{std::max(0.f,speed-input*maximum),input};
	}
	// Units/second, seconds/tick; input is the magnitude opposite velocity.
	inline std::optional<brake_result> predict_brake( float speed, float target, float max_speed,
		float friction, float stop_speed, float acceleration, float surface, float interval )
	{
		for (float value : {speed,target,max_speed,friction,stop_speed,acceleration,surface,interval})
			if (!std::isfinite(value) || value < 0.f) return {};
		if (max_speed <= 0.f || interval <= 0.f) return {};
		const float after_friction=std::max(0.f,speed-friction*surface*std::max(speed,stop_speed)*interval);
		const float maximum=acceleration*max_speed*surface*interval;
		const float input=maximum > 0.f ? std::clamp((after_friction-target)/maximum,0.f,1.f) : 0.f;
		return brake_result{std::max(0.f,after_friction-input*maximum),input};
	}
	inline bool primary_ready( int command_tick, int next_tick, int local_tick, int last_tick,
		float now, float last_time, std::optional<float> cycle )
	{
		if (command_tick <= 0 || next_tick < 0 || local_tick <= 0 || !std::isfinite(now) || !std::isfinite(last_time)) return false;
		if (command_tick < next_tick || std::int64_t(local_tick)-last_tick < 2) return false;
		if (last_time >= 0.f && cycle) {
			if (!std::isfinite(*cycle) || *cycle <= 0.f) return false;
			if (double(now)-last_time < *cycle) return false;
		}
		return true;
	}
}
