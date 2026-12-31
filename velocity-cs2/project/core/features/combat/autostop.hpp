#pragma once
#include <utilities/math/math.hpp>
#include <utilities/cstypes.hpp>
#include <core/systems/prediction.hpp>
#include <core/systems/convars.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>

namespace velocity::game { struct local_player; }

namespace features::combat::autostop {
	struct options { bool air{}, early{}, between_shots{}, full_stop{}; };
	struct motion {
		math::vector3 velocity{};
		float weapon_max_speed{};
		bool on_ground{}, is_scoped{};
	};
	struct stop_prediction { math::vector3 eye{}; float inaccuracy{}; };

	[[nodiscard]] options for_weapon(std::uint32_t type);
	inline float target_speed(const motion& state, options config)
	{
		return config.full_stop ? 0.f : state.weapon_max_speed * (0.34f * 0.99f);
	}
	inline bool needs_stop(const motion& state, options config)
	{
		const float speed = state.velocity.length_2d();
		if (!std::isfinite(speed) || !std::isfinite(state.weapon_max_speed) || state.weapon_max_speed <= 0.f) return false;
		return state.on_ground ? speed > target_speed(state,config) + 0.5f : config.air && speed > target_speed(state,config) + 0.9f;
	}
	inline bool wait_for_stop(const motion& state, options config)
	{
		return config.full_stop && needs_stop(state,config);
	}
	inline bool allows_stop(bool ready, options config) { return ready || config.between_shots; }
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
	inline std::optional<brake_result> predict_air_brake( float speed, float target, float max_speed,
		float acceleration, float surface, float interval )
	{
		for ( float value : {speed,target,max_speed,acceleration,surface,interval} )
			if ( !std::isfinite(value) || value < 0.f ) return {};
		if ( max_speed <= 0.f || interval <= 0.f ) return {};
		const float maximum=acceleration*max_speed*surface*interval;
		if ( !std::isfinite(maximum) ) return {};
		const float input=maximum > 0.f ? std::clamp((speed-target)/maximum,0.f,1.f) : 0.f;
		return brake_result{std::max(0.f,speed-input*maximum),input};
	}
	// Units/second, seconds/tick; input is the magnitude opposite velocity.
	// Matches CS2 CCSPlayer_MovementServices::Accelerate (second-dump-audit 0x2d0840 / 0x2d1490):
	// accel_wish = max(250, wish_speed), weapon accel_scale = min(1, weapon_max_speed / 250) when
	// sv_accelerate_use_weapon_speed is enabled and (!crouching || (scoped && weapon_max_speed * 0.52 < 110)).
	inline std::optional<brake_result> predict_brake( float speed, float target, float max_speed,
		float friction, float stop_speed, float acceleration, float surface, float interval,
		float weapon_max_speed = 250.f, bool use_weapon_speed = true, bool crouching = false, bool scoped = false )
	{
		for (float value : {speed,target,max_speed,friction,stop_speed,acceleration,surface,interval,weapon_max_speed})
			if (!std::isfinite(value) || value < 0.f) return {};
		if (max_speed <= 0.f || interval <= 0.f) return {};
		const float after_friction=std::max(0.f,speed-friction*surface*std::max(speed,stop_speed)*interval);
		float accel_scale = 1.f;
		if (use_weapon_speed && weapon_max_speed > 0.f) {
			const bool slow_scoped = scoped && (weapon_max_speed * 0.52f < 110.f);
			if (!crouching || slow_scoped) {
				accel_scale = std::min(1.f, weapon_max_speed / 250.f);
			}
		}
		const float accel_wish = std::max(250.f, max_speed);
		const float maximum = acceleration * accel_wish * accel_scale * surface * interval;
		const float input = maximum > 0.f ? std::clamp((after_friction - target) / maximum, 0.f, 1.f) : 0.f;
		return brake_result{std::max(0.f, after_friction - input * maximum), input};
	}

	[[nodiscard]] std::optional<math::vector3> movement(const systems::prediction::state& pre,
		const motion& state, options config,
		const velocity::game::convar_frame& cv, float duck_amount, bool requested_duck);
	[[nodiscard]] std::optional<stop_prediction> predict_stop(const motion& ctx, options config,
		const math::vector3& current_eye, const velocity::game::local_player& local);
}
