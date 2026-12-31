// ================================================================================
// Velocity CS2 Lagcomp Extrapolation — Reworked Kinematic + Step-Up + Gap-Gated
// Extrapolates bounded stalls between observed simulation updates; models ground/air acceleration, curved airstrafe yaw,
// estimated stair stepping and gravity/wall-slide collisions.
// ================================================================================

#include <core/features/combat/combat.hpp>
#include <core/features/combat/accuracy.hpp>
#include <core/features/combat/movement_prediction.hpp>
#include <core/features/combat/history_timing.hpp>
#include <core/features/combat/network_timing.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/settings.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/math/math.hpp>
#include <utilities/cstypes.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace features::combat {
	using velocity::game::combat_offset;

	bool shared::lagcomp::predict_movement( extrapolation_data& data, std::uintptr_t skip_entity, float sv_gravity, float standable_normal ) const
	{
		if ( !finite_vector(data.origin) || !finite_vector(data.velocity) ||
			!valid_prediction_hull(data.obb_mins,data.obb_maxs) || !std::isfinite(sv_gravity) || sv_gravity<0.f ||
			!std::isfinite(standable_normal) || standable_normal<=0.f || standable_normal>1.f ) return false;

		const bool was_grounded = ( data.flags & 1 ) != 0;
		if ( was_grounded )
		{
			data.velocity.z = 0.0f;
		}
		else
		{
			data.velocity.z -= sv_gravity * cstypes::tick_interval * 0.5f;
		}

		const auto move_end = data.origin + data.velocity * cstypes::tick_interval;
		// Use native CS2 player movement bbox trace (MASK_PLAYERSOLID + player clip brushes)
		// instead of bullet trace mask 0x1c3003.
		auto trace_opt = velocity::game::trace_player_bbox(
			data.origin, move_end,
			data.obb_mins, data.obb_maxs,
			skip_entity );
		if ( !trace_opt || trace_opt->all_solid ) return false;
		auto trace_result = *trace_opt;

		// Inherited 18-unit stair estimate; native step-solver equivalence is unverified.
		bool stepped_up = false;
		if ( was_grounded && trace_result.fraction < 1.0f && trace_result.normal.z < standable_normal )
		{
			constexpr float k_step_height = 18.0f;
			const math::vector3 step_up_start{ data.origin.x, data.origin.y, data.origin.z + k_step_height };
			const auto up_tr = velocity::game::trace_player_bbox(
				data.origin, step_up_start, data.obb_mins, data.obb_maxs, skip_entity );
			if ( up_tr && !up_tr->all_solid )
			{
				const math::vector3 step_fwd_end = up_tr->end + math::vector3{ data.velocity.x * cstypes::tick_interval,
																			   data.velocity.y * cstypes::tick_interval, 0.0f };
				const auto fwd_tr = velocity::game::trace_player_bbox(
					up_tr->end, step_fwd_end, data.obb_mins, data.obb_maxs, skip_entity );
				if ( fwd_tr && !fwd_tr->all_solid && fwd_tr->fraction > trace_result.fraction + 0.05f )
				{
					const math::vector3 down_end{ fwd_tr->end.x, fwd_tr->end.y, fwd_tr->end.z - k_step_height - 2.0f };
					const auto down_tr = velocity::game::trace_player_bbox(
						fwd_tr->end, down_end, data.obb_mins, data.obb_maxs, skip_entity );
					if ( down_tr && !down_tr->all_solid && down_tr->fraction < 1.0f && down_tr->normal.z >= standable_normal )
					{
						trace_result = *down_tr;
						stepped_up = true;
					}
				}
			}
		}

		// Standard wall-slide clipping when not stepped up
		if ( !stepped_up && trace_result.fraction < 1.0f )
		{
			float remaining_time = cstypes::tick_interval;
			for ( int i = 0; i < 2; ++i )
			{
				const float dot = data.velocity.dot( trace_result.normal );
				if ( dot < 0.0f )
				{
					data.velocity -= trace_result.normal * dot;
				}
				remaining_time *= ( 1.0f - std::clamp( trace_result.fraction, 0.0f, 1.0f ) );
				if ( remaining_time <= 1e-4f ) break;
				const auto clip_end = trace_result.end + data.velocity * remaining_time;
				const auto next_trace = velocity::game::trace_player_bbox(
					trace_result.end, clip_end, data.obb_mins, data.obb_maxs, skip_entity );
				if ( !next_trace || next_trace->all_solid ) return false;
				trace_result = *next_trace;
				if ( trace_result.fraction == 1.0f ) break;
			}
		}

		data.origin = trace_result.end;

		// Ground check (skip only when actively rising fast)
		const math::vector3 ground_end{ data.origin.x, data.origin.y, data.origin.z - 2.0f };
		std::optional<velocity::game::trace_result> ground_opt;
		if ( data.velocity.z <= 0.0f )
		{
			ground_opt = velocity::game::trace_player_bbox(
				data.origin, ground_end, data.obb_mins, data.obb_maxs, skip_entity );
			if ( !ground_opt || ground_opt->all_solid ) return false;
		}

		data.flags &= ~1;
		if ( ground_opt && data.velocity.z <= 0.0f && ground_opt->fraction < 1.0f && ground_opt->normal.z >= standable_normal )
		{
			data.flags |= 1;
			data.origin = ground_opt->end;
			data.velocity.z = 0.0f;
		}
		else
		{
			// Apply second half-tick gravity (or initial half-tick drop when stepping off a ledge).
			data.velocity.z -= sv_gravity * cstypes::tick_interval * 0.5f;
		}

		if ( data.velocity.x != 0.0f || data.velocity.y != 0.0f )
		{
			data.direction = std::atan2f( data.velocity.y, data.velocity.x ) * ( 180.0f / std::numbers::pi_v<float> );
		}
		return true;
	}

	std::optional<shared::lagcomp::record> shared::lagcomp::extrapolate( std::uintptr_t pawn )
	{
		if ( !settings::g_combat.m_lagcomp.extrapolation.value )
		{
			return std::nullopt;
		}

		const auto configured_max = std::clamp( settings::g_combat.m_lagcomp.max_extrapolate_ticks.value, 0, settings::combat::lagcomp_settings::max_prediction_ticks );
		if ( configured_max <= 0 )
		{
			return std::nullopt;
		}

		auto it = this->m_records.find( pawn );
		if ( it == this->m_records.end( ) || it->second.updates.empty( ) )
		{
			return std::nullopt;
		}

		const auto& updates = it->second.updates;
		const auto& latest = updates.front();
		if ( !latest.valid || !it->second.live.valid )
		{
			return std::nullopt;
		}

		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->current_time ) return std::nullopt;

		// Network age includes ordinary latency and interpolation. Predict only
		// the time this particular update has actually stopped advancing locally.
		// Never extrapolate across true spawn/map teleports, but DO extrapolate
		// lagcomp-breaking movement chokes (broke_lc with preserved kinematics).
		if ( !latest.received_time || latest.teleported ) return std::nullopt;
		const int ticks_to_extrapolate = stalled_update_ticks( *local->current_time,
			*latest.received_time, cstypes::tick_interval, configured_max );
		const int min_stall = ( latest.broke_lc && latest.has_prev_kinematics ) ? 1 : 2;
		if ( ticks_to_extrapolate < min_stall ) return std::nullopt;

		const auto velocity = latest.velocity;
		if ( !std::isfinite( velocity.x ) || !std::isfinite( velocity.y ) || !std::isfinite( velocity.z ) )
		{
			return std::nullopt;
		}
		const float speed = std::hypot( velocity.x, velocity.y );
		if ( !std::isfinite(speed) ) return {};
		const bool grounded = ( latest.flags & 1 ) != 0;
		if ( speed < 5.0f && grounded )
		{
			return std::nullopt;
		}

		float direction = 0.0f;
		if ( speed > 0.1f )
		{
			direction = std::atan2f( velocity.y, velocity.x ) * ( 180.0f / std::numbers::pi_v<float> );
		}

		// Estimate smooth yaw curvature (airstrafing / turning) and speed trend (accelerating vs braking)
		float direction_change = 0.0f;
		float speed_delta_per_tick = 0.0f;
		const bool has_prev_rec = ( updates.size() > 1 && updates[1].valid );
		if ( has_prev_rec || latest.has_prev_kinematics )
		{
			const math::vector3 prev_vel = has_prev_rec ? updates[1].velocity : latest.prev_velocity;
			const float prev_sim = has_prev_rec ? updates[1].simulation_time : latest.prev_sim_time;
			const float dt = latest.simulation_time - prev_sim;
			if ( finite_vector(prev_vel) && dt > 0.001f && dt < 0.25f )
			{
				const float dt_ticks = dt / cstypes::tick_interval;
				const float prev_speed = std::hypot( prev_vel.x, prev_vel.y );
				if ( speed > 10.0f && prev_speed > 10.0f )
				{
					const float prev_dir = std::atan2f( prev_vel.y, prev_vel.x ) * ( 180.0f / std::numbers::pi_v<float> );
					float angle_diff = std::remainderf( direction - prev_dir, 360.0f );
					const float max_turn = grounded ? 10.0f : 18.0f;
					if ( std::fabsf( angle_diff ) <= 60.0f )
					{
						direction_change = std::clamp( angle_diff / dt_ticks, -max_turn, max_turn );
					}
				}
				// Damped speed trend so braking enemies don't get overshot
				const float raw_dv = ( speed - prev_speed ) / dt_ticks;
				speed_delta_per_tick = std::clamp( raw_dv * 0.55f, -32.0f, 18.0f );
			}
		}

		const auto collision = memory::safe_read<std::uintptr_t>(
			pawn + combat_offset( { "C_BaseEntity", "m_pCollision" } ) ).value_or( 0 );
		if ( !collision ) return {};
		const auto mins=memory::safe_read<math::vector3>(collision+combat_offset({"CCollisionProperty","m_vecMins"}));
		const auto maxs=memory::safe_read<math::vector3>(collision+combat_offset({"CCollisionProperty","m_vecMaxs"}));
		if ( !mins || !maxs || !valid_prediction_hull(*mins,*maxs) ) return {};
		const auto obb_mins=*mins, obb_maxs=*maxs;

		extrapolation_data data{ };
		data.origin = latest.origin;
		data.velocity = velocity;
		data.obb_mins = obb_mins;
		data.obb_maxs = obb_maxs;
		data.flags = latest.flags;
		data.sim_time = latest.simulation_time;
		data.direction = direction;

		const auto& cv = velocity::game::latest_convars( );
		if ( !cv.gravity || !cv.standable_normal ) return {};
		if ( speed_delta_per_tick < -6.f && (!cv.friction || !cv.stop_speed ||
			!std::isfinite(*cv.friction) || *cv.friction<0.f || !std::isfinite(*cv.stop_speed) || *cv.stop_speed<0.f) ) return {};

		const float ground_cap = std::fmaxf( speed, 250.0f );
		for ( int i = 0; i < ticks_to_extrapolate; ++i )
		{
			// Decay turn rate slightly each extrapolated tick so we don't spiral on multi-tick choke
			const float decay = std::pow( 0.85f, static_cast<float>( i ) );
			data.direction = std::remainderf( data.direction + direction_change * decay, 360.0f );

			float cur_speed = std::hypot( data.velocity.x, data.velocity.y );
			if ( speed_delta_per_tick < -6.0f && ( data.flags & 1 ) )
			{
				// Enemy is actively counter-strafing/braking on ground — apply Source 2 friction
				const float drop = std::fmaxf( cur_speed, *cv.stop_speed ) * *cv.friction * cstypes::tick_interval;
				cur_speed = std::fmaxf( 0.0f, cur_speed - drop );
			}
			else
			{
				// Preserve airborne bhop/strafe speeds instead of capping to 320 u/s
				const float max_cap = ( data.flags & 1 ) ? ground_cap : std::fmaxf( cur_speed, 480.0f );
				cur_speed = std::clamp( cur_speed + speed_delta_per_tick * decay, 0.0f, max_cap );
			}

			const float rad = data.direction * ( std::numbers::pi_v<float> / 180.0f );
			data.velocity.x = std::cosf( rad ) * cur_speed;
			data.velocity.y = std::sinf( rad ) * cur_speed;

			data.sim_time += cstypes::tick_interval;
			if ( !this->predict_movement( data, pawn, *cv.gravity, *cv.standable_normal ) ) return std::nullopt;

			// If wall-slide collision cut horizontal speed, stop applying pre-collision
			// acceleration/turn trends so subsequent ticks don't push back into the wall.
			const float post_speed = std::hypot( data.velocity.x, data.velocity.y );
			if ( cur_speed > 20.0f && post_speed < cur_speed * 0.85f )
			{
				speed_delta_per_tick = 0.0f;
				direction_change = 0.0f;
			}
		}

		const auto origin_delta = data.origin - latest.origin;
		if ( !finite_vector(data.origin) || !finite_vector(data.velocity) || !std::isfinite(data.sim_time) ||
			!std::isfinite(origin_delta.length_sqr()) || origin_delta.length_sqr( ) < 0.04f )
		{
			return std::nullopt;
		}

		record extrap_record = latest;
		extrap_record.origin = data.origin;
		extrap_record.velocity = data.velocity;
		extrap_record.flags = data.flags;
		extrap_record.simulation_time = data.sim_time;
		extrap_record.tick = static_cast<int>( std::round( data.sim_time / cstypes::tick_interval ) );
		extrap_record.current_pose = false;
		extrap_record.extrapolated = true;

		for ( int i = 0; i < extrap_record.bone_count && i < 128; ++i )
		{
			extrap_record.bones[ i ].position = latest.bones[ i ].position + origin_delta;
		}

		return extrap_record;
	}

} // namespace features::combat
