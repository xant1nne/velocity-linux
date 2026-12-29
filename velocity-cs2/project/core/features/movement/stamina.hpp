#pragma once
#include <algorithm>
#include <cmath>
#include <optional>

namespace features::movement {
	// second-dump-audit-20261205, recovered RVAs 0x134b30, 0x132d20,
	// 0x12c850, 0x11e950, 0x136cf0. See docs/MOVEMENT_STAMINA.md.
	struct stamina_physics {
		float recovery{}, maximum{}, jump_cost{}, land_cost{};
		[[nodiscard]] bool valid() const {
			for (const float value : {recovery, maximum, jump_cost, land_cost})
				if (!std::isfinite(value) || value < 0.f || value > 100000.f) return false;
			return true;
		}
	};
	struct movement_resources {
		float stamina{}, duck_speed{};
		bool duck_held{}, crouched{};
		[[nodiscard]] bool valid() const {
			return std::isfinite(stamina) && stamina >= 0.f && stamina <= 1048576.f &&
				std::isfinite(duck_speed) && duck_speed >= 0.f && duck_speed <= 8.f;
		}
		[[nodiscard]] float speed_scale() const {
			const float scale = std::clamp(1.f - stamina / 100.f, 0.f, 1.f);
			return scale * scale;
		}
		void recover(float seconds, const stamina_physics& physics) {
			stamina = std::max(0.f, stamina - seconds * physics.recovery);
			duck_speed = std::min(8.f, duck_speed + seconds * 3.f);
		}
		// Eligibility is evaluated after the button-edge penalty and before recovery.
		[[nodiscard]] bool set_air_duck(bool held) {
			if (held != duck_held) duck_speed = std::max(0.f, duck_speed - 2.f);
			duck_held = held;
			crouched = held && duck_speed >= 1.5f;
			return !held || crouched;
		}
		void land(float fall_speed, const stamina_physics& physics) {
			stamina = std::clamp(stamina + fall_speed * physics.land_cost, 0.f, physics.maximum);
		}
		[[nodiscard]] float jump(float desired_vertical, float old_vertical, float accumulated_impulse,
			const stamina_physics& physics) {
			const float vertical = desired_vertical * std::clamp(1.f - stamina / 100.f, 0.f, 1.f);
			const float impulse = vertical - old_vertical + accumulated_impulse;
			stamina = std::clamp(stamina + impulse * physics.jump_cost, 0.f, physics.maximum);
			return vertical;
		}
	};
	struct jumpbug_resources {
		movement_resources state;
		stamina_physics physics;
	};
	struct jumpbug_resource_prediction {
		movement_resources end;
		float jump_velocity{};
	};
	[[nodiscard]] inline std::optional<jumpbug_resource_prediction> predict_jumpbug_resources(
		const jumpbug_resources& resources, float release, float jump_impulse, bool restore_duck = false) {
		if (!resources.state.valid() || !resources.physics.valid() || !std::isfinite(release) ||
			release < 0.f || release >= 1.f || !std::isfinite(jump_impulse) || jump_impulse < 0.f) return {};
		constexpr float tick = 1.f / 64.f;
		auto state = resources.state;
		// Mirror the emitted crouch event, including the case where the button
		// was held but the engine has not accepted a full crouch yet.
		if (!state.crouched && !state.set_air_duck(true)) return {};
		state.recover(release * tick, resources.physics);
		(void)state.set_air_duck(false);
		const float vertical = state.jump(jump_impulse, 0.f, 0.f, resources.physics);
		if (vertical <= 0.f) return {};
		const bool restore = restore_duck && release + tick < 1.f;
		if (restore) {
			state.recover(tick * tick, resources.physics);
			(void)state.set_air_duck(true);
			state.recover((1.f - release - tick) * tick, resources.physics);
		} else state.recover((1.f - release) * tick, resources.physics);
		return jumpbug_resource_prediction{state, vertical};
	}
}
