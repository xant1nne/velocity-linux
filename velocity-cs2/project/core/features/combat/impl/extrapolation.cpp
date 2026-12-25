
// ================================================================================
// [METADATA]
// BOT=https://t.me/imguisource_bot
// MAIN_CHANNEL=https://t.me/ImGui_Source_FIXNEY
// EXTRA_CHANNEL=https://t.me/il2cpp_src
// ================================================================================

#include <core/features/combat/combat.hpp>
#include <core/features/combat/accuracy.hpp>
#include <core/features/combat/history_timing.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/settings.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/math/math.hpp>
#include <utilities/cstypes.hpp>
#include <utilities/debug_log.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <chrono>

namespace features::combat {
	using velocity::game::combat_offset;

	bool shared::lagcomp::predict_movement( extrapolation_data& data, std::uintptr_t skip_entity ) const
	{
		const auto& cv = velocity::game::latest_convars( );
		const float sv_gravity = cv.gravity.value_or( 800.0f );

		const auto was_grounded = ( data.flags & 1 ) != 0; // cstypes::entity_flags::on_ground == 1
		if ( was_grounded )
		{
			data.velocity.z = 0.0f;
		}
		else
		{
			data.velocity.z -= sv_gravity * cstypes::tick_interval * 0.5f;
		}

		const auto move_end = data.origin + data.velocity * cstypes::tick_interval;

		auto trace_opt = velocity::game::trace_hull(
			data.origin, move_end,
			data.obb_mins, data.obb_maxs,
			skip_entity, 0x1c3003, 4
		);
		if ( !trace_opt || trace_opt->all_solid ) return false;
		auto trace_result = *trace_opt;

		auto remaining_time = cstypes::tick_interval;
		if ( trace_result.fraction != 1.0f )
		{
			for ( auto i = 0; i < 2; ++i )
			{
				const auto dot = data.velocity.dot( trace_result.normal );
				data.velocity -= trace_result.normal * dot;

				const auto adjust = data.velocity.dot( trace_result.normal );
				if ( adjust < 0.0f )
				{
					data.velocity -= trace_result.normal * adjust;
				}

				remaining_time *= 1.0f - std::clamp( trace_result.fraction, 0.0f, 1.0f );
				const auto clip_end = trace_result.end + data.velocity * remaining_time;

				auto next_trace = velocity::game::trace_hull(
					trace_result.end, clip_end,
					data.obb_mins, data.obb_maxs,
					skip_entity, 0x1c3003, 4
				);
				if ( !next_trace || next_trace->all_solid ) return false;
				trace_result = *next_trace;

				if ( trace_result.fraction == 1.0f )
				{
					break;
				}
			}
		}

		data.origin = trace_result.end;

		const auto ground_end = math::vector3{ data.origin.x, data.origin.y, data.origin.z - 2.0f };
		// An upward-moving pawn cannot satisfy the landing condition below.
		// Avoid one collision query per predicted tick until it starts falling.
		std::optional<velocity::game::trace_result> ground_opt;
		if ( data.velocity.z <= 0.0f ) ground_opt = velocity::game::trace_hull(
			data.origin, ground_end, data.obb_mins, data.obb_maxs, skip_entity, 0x1c3003, 4 );
		if ( data.velocity.z <= 0.0f && ( !ground_opt || ground_opt->all_solid ) ) return false;

		data.flags &= ~1; // clear on_ground

		if ( ground_opt && data.velocity.z <= 0.0f && ground_opt->fraction != 1.0f && ground_opt->normal.z > 0.7f )
		{
			data.flags |= 1; // set on_ground
			data.velocity.z = 0.0f;
		}
		else if ( !was_grounded )
		{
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



		auto it = this->m_records.find( pawn );
		if ( it == this->m_records.end( ) || it->second.empty( ) )
		{
			return std::nullopt;
		}

		const auto& latest = it->second.front( );
		if ( !latest.is_valid( ) )
		{
			return std::nullopt;
		}

		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->current_time ) return std::nullopt;
		const auto gap = *local->current_time - latest.simulation_time;
		if ( !std::isfinite( gap ) || gap < -0.05f || gap > 0.25f ) return std::nullopt;
		// Following NL's model: lag compensation already rewinds the target to what
		// the client rendered, so at most 1 tick (sampling -> outgoing command)
		// should be covered by extrapolation instead of multi-tick overshooting.
		const auto configured_max = std::clamp( settings::g_combat.m_lagcomp.max_extrapolate_ticks.value, 0, 1 );
		if ( configured_max <= 0 ) return std::nullopt;
		const auto ticks_to_extrapolate = 1;
		const auto velocity = latest.velocity;
		if ( !std::isfinite( velocity.x ) || !std::isfinite( velocity.y ) || !std::isfinite( velocity.z ) )
		{
			return std::nullopt;
		}
		const auto speed = std::sqrtf( velocity.x * velocity.x + velocity.y * velocity.y );
		if ( velocity.length_sqr( ) < 0.01f && ( latest.flags & 1 ) ) // on_ground
		{
			return std::nullopt;
		}

		float direction = 0.0f;
		if ( velocity.x != 0.0f || velocity.y != 0.0f )
		{
			direction = std::atan2f( velocity.y, velocity.x ) * ( 180.0f / std::numbers::pi_v<float> );
		}

		float direction_change = 0.0f;

		if ( it->second.size( ) > 1 )
		{
			const auto& prev = it->second[ 1 ];
			if ( prev.valid )
			{
				const auto dt = latest.simulation_time - prev.simulation_time;
				if ( dt > 0.0f )
				{
					const auto previous_speed = std::sqrtf( prev.velocity.x * prev.velocity.x + prev.velocity.y * prev.velocity.y );
					if ( speed > 0.1f && previous_speed > 0.1f )
					{
						const auto prev_dir = std::atan2f( prev.velocity.y, prev.velocity.x ) * ( 180.0f / std::numbers::pi_v<float> );
						auto angle_diff = direction - prev_dir;
						while ( angle_diff > 180.0f ) angle_diff -= 360.0f;
						while ( angle_diff < -180.0f ) angle_diff += 360.0f;
						if ( std::fabsf( angle_diff ) <= 35.0f )
						{
							direction_change = ( angle_diff / dt ) * cstypes::tick_interval;
						}
					}
				}
			}
		}

		if ( std::fabsf( direction_change ) > 6.0f )
		{
			direction_change = 0.0f;
		}

		const auto collision = memory::safe_read<std::uintptr_t>(
			pawn + combat_offset( { "C_BaseEntity", "m_pCollision" } ) ).value_or( 0 );
		math::vector3 obb_mins{ -16.0f, -16.0f, 0.0f };
		math::vector3 obb_maxs{ 16.0f, 16.0f, 72.0f };

		if ( collision )
		{
			const auto mins = memory::safe_read<math::vector3>( collision + combat_offset( { "CCollisionProperty", "m_vecMins" } ) );
			const auto maxs = memory::safe_read<math::vector3>( collision + combat_offset( { "CCollisionProperty", "m_vecMaxs" } ) );
			if ( mins && maxs )
			{
				obb_mins = *mins;
				obb_maxs = *maxs;
			}
		}

		extrapolation_data data{ };
		data.origin = latest.origin;
		data.velocity = velocity;
		data.obb_mins = obb_mins;
		data.obb_maxs = obb_maxs;
		data.flags = latest.flags;
		data.sim_time = latest.simulation_time;
		data.direction = direction;

		for ( auto i = 0; i < ticks_to_extrapolate; ++i )
		{
			data.direction += direction_change;
			while ( data.direction > 180.0f ) data.direction -= 360.0f;
			while ( data.direction < -180.0f ) data.direction += 360.0f;

			const auto rad = data.direction * ( std::numbers::pi_v<float> / 180.0f );
			const auto current_speed = std::sqrtf( data.velocity.x * data.velocity.x + data.velocity.y * data.velocity.y );
			data.velocity.x = std::cosf( rad ) * current_speed;
			data.velocity.y = std::sinf( rad ) * current_speed;

			data.sim_time += cstypes::tick_interval;

			if ( !this->predict_movement( data, pawn ) ) return std::nullopt;
		}

		const auto origin_delta = data.origin - latest.origin;
		if ( origin_delta.length_sqr( ) < 0.01f )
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

		// Translate the pose rigidly by the 1-tick predicted origin delta (NL model)
		// without amplifying per-bone animation jitter.
		for ( auto i = 0; i < extrap_record.bone_count && i < 128; ++i )
		{
			extrap_record.bones[ i ].position = latest.bones[ i ].position + origin_delta;
		}

		return extrap_record;
	}

} // namespace features::combat
