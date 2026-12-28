#pragma once
#include <core/settings.hpp>
#include <core/systems/convars.hpp>
#include <core/features/combat/network_timing.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <cmath>
#include <chrono>

namespace features::combat {
	inline bool history_discontinuity( std::uintptr_t previous_node, std::uintptr_t current_node,
		const math::vector3& previous_origin, const math::vector3& current_origin,
		float previous_time, float current_time )
	{
		const float dx=current_origin.x-previous_origin.x, dy=current_origin.y-previous_origin.y,
			dz=current_origin.z-previous_origin.z;
		return previous_node != current_node || current_time < previous_time ||
			dx*dx + dy*dy + dz*dz > 64.f*64.f;
	}
	inline bool plausible_hitbox_bone( const math::vector3& origin, const math::vector3& bone )
	{
		const float dx=bone.x-origin.x, dy=bone.y-origin.y, dz=bone.z-origin.z;
		const float distance=dx*dx+dy*dy+dz*dz;
		return std::isfinite( distance ) && distance <= 256.f*256.f;
	}
	inline int configured_history_ticks( )
	{
		const auto configured_ms = settings::g_combat.m_ragebot.effective_backtrack_limit_ms( );
		return std::clamp( int( std::lround( float( configured_ms ) / settings::combat::ragebot::history_tick_ms ) ),
			settings::combat::ragebot::history_min_ticks, settings::combat::ragebot::history_max_ticks );
	}
	inline int history_ticks_from_ping( int ping )
	{
		const auto max_unlag = velocity::game::latest_convars().max_unlag;
		if ( !max_unlag ) return 1;
		return history_window_ticks( ping, *max_unlag, settings::combat::ragebot::history_tick_ms * .001f, configured_history_ticks( ) );
	}
	inline int extrapolation_ticks( float age, float tick_interval, int /*history_ticks*/ )
	{
		if ( !std::isfinite( age ) || !std::isfinite( tick_interval ) || tick_interval <= 0.f ||
			 age < -tick_interval || age > settings::combat::ragebot::history_max_ticks * tick_interval ) return -1;
		const auto age_ticks = int( std::floor( std::max( 0.f, age ) / tick_interval ) );
		return std::min( age_ticks, settings::combat::ragebot::history_max_ticks );
	}
	inline int automatic_history_ticks( )
	{
		using clock = std::chrono::steady_clock;
		static thread_local auto next = clock::time_point{};
		static thread_local int cached = 1;
		const auto now = clock::now( );
		if ( now < next ) return cached;
		next = now + std::chrono::milliseconds( 100 );
		// Controller ping is a round-trip estimate. One-way delay is only an
		// approximation; clamp the horizon by sv_maxunlag. When ping cannot be
		// read, still honor the configured backtrack limit instead of collapsing
		// the rewind window to 1 tick.
		cached = history_ticks_from_ping( 0 );
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		const auto* layout = velocity::game::current_player_bindings( );
		const auto controller = local && entities ? entities->by_handle( local->controller_handle ) : std::nullopt;
		if ( !controller || !layout || !layout->ping || memory::safe_read<std::uintptr_t>( controller->object ) != layout->controller_vtable ) return cached;
		const auto ping = memory::safe_read<int>( controller->object + layout->ping );
		if ( !ping || *ping < 0 || *ping > 10000 ) return cached;
		cached = history_ticks_from_ping( *ping );
		return cached;
	}
	inline int automatic_history_ms( )
	{
		return int( std::lround( automatic_history_ticks( ) * settings::combat::ragebot::history_tick_ms ) );
	}
}
