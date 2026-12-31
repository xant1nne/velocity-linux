#include <core/features/combat/autostop.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/accuracy.hpp>
#include <core/settings.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/tracing.hpp>
#include <utilities/memory/memory.hpp>

namespace features::combat::autostop {
	using velocity::game::combat_offset;
	options for_weapon(std::uint32_t type)
	{
		const auto& config = settings::g_combat.m_ragebot.get_group(type);
		return {config.autostop_in_air.value,config.autostop_early.value,
			config.autostop_between_shots.value,config.autostop_full_stop.value};
	}

	std::optional<math::vector3> movement(const systems::prediction::state& pre,
		const motion& state, options config,
		const velocity::game::convar_frame& cv, float duck_amount, bool requested_duck)
	{
		const float speed = pre.networked_velocity.length_2d();
		if (!std::isfinite(speed) || state.weapon_max_speed <= 1.f) return {};
		const bool crouching = (pre.flags & 2u) || duck_amount > 0.f || requested_duck;
		const float stamina = std::max(0.f,pre.stamina - cv.stamina_recovery.value_or(60.f)*cstypes::tick_interval);
		const float max_speed = effective_move_speed(state.weapon_max_speed,stamina,duck_amount,crouching);
		if (state.on_ground && speed <= 0.9f) return math::vector3{};
		std::optional<brake_result> brake;
		if (state.on_ground) {
			if (cv.friction && cv.stop_speed && cv.acceleration && max_speed > 0.f)
				brake = predict_brake(speed,target_speed(state,config),max_speed,*cv.friction,
					*cv.stop_speed,*cv.acceleration,pre.surface_friction,cstypes::tick_interval,
					state.weapon_max_speed,cv.accelerate_use_weapon_speed.value_or(true),crouching,state.is_scoped);
		} else if (config.air && speed > 0.9f && cv.air_acceleration && max_speed > 0.f) {
			brake = predict_air_brake(speed,target_speed(state,config),max_speed,*cv.air_acceleration,pre.surface_friction,cstypes::tick_interval);
		}
		if (!brake || (!state.on_ground && brake->input <= 0.f)) return {};
		return math::vector3{pre.networked_velocity.x,pre.networked_velocity.y,0.f} * (-brake->input/speed);
	}

	std::optional<stop_prediction> predict_stop(const motion& ctx, options config,
		const math::vector3& current_eye, const velocity::game::local_player& local)
	{
		const auto speed = ctx.velocity.length_2d( );
		if ( !ctx.on_ground )
		{
			if ( !config.air || speed <= 0.9f )
			{
				return std::nullopt;
			}
			const auto cv=velocity::game::latest_convars();
			const auto entities=velocity::game::runtime_entities();
			const auto pawn=entities ? entities->by_handle(local.pawn_handle) : std::nullopt;
			const auto movement=pawn ? memory::safe_read<std::uintptr_t>(pawn->object+combat_offset({"C_BasePlayerPawn","m_pMovementServices"})) : std::nullopt;
			const auto pre=pawn && movement ? systems::prediction::capture_prestate(pawn->object,*movement) : std::nullopt;
			const auto hulls=systems::prediction::movement_hulls();
			if ( !pawn || !pre || !hulls || !cv.gravity || !cv.air_acceleration || !cv.standable_normal ||
				!std::isfinite(*cv.gravity) || *cv.gravity<0.f || !std::isfinite(*cv.standable_normal) ||
				*cv.standable_normal<=0.f || *cv.standable_normal>1.f ) return {};
			auto velocity=pre->networked_velocity;
			auto origin=pre->origin;
			static thread_local std::optional<std::uint32_t> duck_off;
			if ( !duck_off ) duck_off = systems::schemas::try_lookup("CCSPlayer_MovementServices", fnv1a::runtime_hash("m_flDuckAmount"));
			const float duck_amt = (duck_off && movement) ? memory::safe_read<float>(*movement + *duck_off).value_or(0.f) : 0.f;
			const bool is_ducking = (pre->flags & 2u) != 0 || duck_amt > 0.f;
			float sim_stamina = pre->stamina;
			const float recovery = cv.stamina_recovery.value_or(60.f);
			const auto hull=(pre->flags & 2u) ? hulls->ducked : hulls->standing;
			for ( int tick=0; tick<10; ++tick ) {
				if ( sim_stamina > 0.f ) sim_stamina = std::max(0.f, sim_stamina - recovery * cstypes::tick_interval);
				const float eff_max = effective_move_speed(ctx.weapon_max_speed, sim_stamina, duck_amt, is_ducking);
				const float horizontal=velocity.length_2d();
				const auto brake=predict_air_brake(horizontal,target_speed(ctx,config),eff_max,*cv.air_acceleration,
					pre->surface_friction,cstypes::tick_interval);
				if ( !brake || brake->input<=0.f ) return {};
				if ( horizontal>0.f ) { velocity.x*=brake->speed/horizontal; velocity.y*=brake->speed/horizontal; }
				velocity.z-=*cv.gravity*cstypes::tick_interval*.5f;
				const auto trace=velocity::game::trace_player_bbox(origin,origin+velocity*cstypes::tick_interval,
					hull.mins,hull.maxs,pawn->object);
				if ( !trace || trace->all_solid ) return {};
				origin=trace->end;
				if ( trace->fraction<1.f ) {
					// A landing changes flags/duck/accuracy; this estimator cannot substitute a native landing simulation.
					if ( trace->normal.z>=*cv.standable_normal ) return {};
					velocity-=trace->normal*std::min(0.f,velocity.dot(trace->normal));
				}
				velocity.z-=*cv.gravity*cstypes::tick_interval*.5f;
				if ( brake->speed<=target_speed(ctx,config)+1.f || tick==9 ) {
					const auto inaccuracy=g_shared.get_inaccuracy_at_velocity(pawn->object,velocity);
					if ( !std::isfinite(inaccuracy) || inaccuracy<0.f ) return {};
					return stop_prediction{current_eye+(origin-pre->origin),inaccuracy};
				}
			}
			return {};
		}

		const auto entities=velocity::game::runtime_entities();
		const auto pawn=entities ? entities->by_handle(local.pawn_handle) : std::nullopt;
		const auto movement=pawn ? memory::safe_read<std::uintptr_t>(pawn->object+combat_offset({"C_BasePlayerPawn","m_pMovementServices"})) : std::nullopt;
		const auto pre=pawn && movement ? systems::prediction::capture_prestate(pawn->object,*movement) : std::nullopt;
		const auto hulls=systems::prediction::movement_hulls();
		const auto cv=velocity::game::latest_convars();
		if (!pawn || !pre || !hulls || !cv.friction || !cv.stop_speed || !cv.acceleration) return {};
		const float target=target_speed(ctx,config);
		if (speed <= target+1.f) return {};
		static thread_local std::optional<std::uint32_t> ground_duck_off;
		if ( !ground_duck_off ) ground_duck_off = systems::schemas::try_lookup("CCSPlayer_MovementServices", fnv1a::runtime_hash("m_flDuckAmount"));
		const float duck_amt = (ground_duck_off && movement) ? memory::safe_read<float>(*movement + *ground_duck_off).value_or(0.f) : 0.f;
		const bool is_ducking = (pre->flags & 2u) != 0 || duck_amt > 0.f;
		float sim_stamina = pre->stamina;
		const float recovery = cv.stamina_recovery.value_or(60.f);
		auto velocity=pre->networked_velocity; velocity.z=0.f;
		auto origin=pre->origin;
		const auto hull=(pre->flags & 2u) ? hulls->ducked : hulls->standing;
		for (int tick=0; tick<15; ++tick) {
			if ( sim_stamina > 0.f ) sim_stamina = std::max(0.f, sim_stamina - recovery * cstypes::tick_interval);
			const float eff_max = effective_move_speed(ctx.weapon_max_speed, sim_stamina, duck_amt, is_ducking);
			const float current_speed=velocity.length_2d();
			const auto brake=predict_brake(current_speed,target,eff_max,*cv.friction,
				*cv.stop_speed,*cv.acceleration,pre->surface_friction,cstypes::tick_interval,
				ctx.weapon_max_speed,cv.accelerate_use_weapon_speed.value_or(true),is_ducking,ctx.is_scoped);
			if (!brake) return {};
			velocity=current_speed > 0.f ? velocity*(brake->speed/current_speed) : math::vector3{};
			const auto trace=velocity::game::trace_player_bbox(origin,origin+velocity*cstypes::tick_interval,hull.mins,hull.maxs,pawn->object);
			if (!trace || trace->all_solid) return {};
			origin=trace->end;
			if (trace->fraction < 1.f) velocity-=trace->normal*std::min(0.f,velocity.dot(trace->normal));
			if (velocity.length_2d() <= target+1.f) {
				const auto inaccuracy=g_shared.get_inaccuracy_at_velocity(pawn->object,velocity);
				if (!std::isfinite(inaccuracy) || inaccuracy<0.f) return {};
				return stop_prediction{current_eye+(origin-pre->origin),inaccuracy};
			}
		}
		return {};
	}

}
