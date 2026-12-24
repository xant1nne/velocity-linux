
// ================================================================================
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Telegram Bot: t.me/imguisource_bot
// ImGui Source: t.me/ImGui_Source_FIXNEY
// shit src 🧨: t.me/il2cpp_src
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// ================================================================================

#pragma once

#include <core/features/esp/visuals.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <mutex>
#include <cstdint>
#include <utility>
#include <vector>
#include <chrono>

namespace features::esp::player {
	using history_matrix = std::array<float, 12>;

	// Convert a complete recorded pose before publishing it to the renderer.
	// The Linux scene-object layout and write path must be verified separately.
	[[nodiscard]] inline std::optional<std::array<history_matrix, 128>> make_history_pose(
		std::span<const velocity::game::bone_data> bones, int count )
	{
		if ( count <= 0 || count > 128 || std::size_t( count ) > bones.size( ) ) return std::nullopt;
		std::array<history_matrix, 128> matrices{ };
		for ( int i = 0; i < count; ++i )
		{
			const auto& b = bones[ i ];
			const auto& q = b.rotation;
			const auto k = b.scale;
			auto& m = matrices[ i ];
			m = {
				k * ( 1.f - 2.f * ( q.y*q.y + q.z*q.z ) ), k * 2.f * ( q.x*q.y - q.w*q.z ), k * 2.f * ( q.x*q.z + q.w*q.y ), b.position.x,
				k * 2.f * ( q.x*q.y + q.w*q.z ), k * ( 1.f - 2.f * ( q.x*q.x + q.z*q.z ) ), k * 2.f * ( q.y*q.z - q.w*q.x ), b.position.y,
				k * 2.f * ( q.x*q.z - q.w*q.y ), k * 2.f * ( q.y*q.z + q.w*q.x ), k * ( 1.f - 2.f * ( q.x*q.x + q.y*q.y ) ), b.position.z
			};
			if ( !std::all_of( m.begin( ), m.end( ), []( float v ) { return std::isfinite( v ); } ) ) return std::nullopt;
		}
		return matrices;
	}

	struct onshot_pose {
		std::uintptr_t pawn{ };
		std::uint32_t handle{ };
		int command{ }, count{ };
		std::array<history_matrix, 128> matrices{ };
	};

	// The command callback owns lag records; never publish pointers into them.
	// Keep one bounded copy per target for the future scene-thread consumer.
	class onshot_pose_queue {
	public:
		void publish( std::uintptr_t pawn, std::uint32_t handle, int command,
			std::span<const velocity::game::bone_data> bones, int count )
		{
			if ( !pawn || !handle || handle >= 0xfffffffe ) return;
			auto matrices = make_history_pose( bones, count );
			if ( !matrices ) return;
			std::lock_guard lock( m_mutex );
			for ( auto& entry : m_pending )
			{
				if ( entry && entry->handle == handle )
				{
					entry = onshot_pose{ pawn, handle, command, count, std::move( *matrices ) };
					return;
				}
			}
			for ( auto& entry : m_pending )
			{
				if ( !entry )
				{
					entry = onshot_pose{ pawn, handle, command, count, std::move( *matrices ) };
					return;
				}
			}
			m_pending[ m_next ] = onshot_pose{ pawn, handle, command, count, std::move( *matrices ) };
			m_next = ( m_next + 1 ) % m_pending.size( );
		}
		[[nodiscard]] std::optional<onshot_pose> take( )
		{
			std::lock_guard lock( m_mutex );
			for ( auto& entry : m_pending )
				if ( entry ) return std::exchange( entry, std::nullopt );
			return std::nullopt;
		}
	private:
		std::mutex m_mutex;
		std::array<std::optional<onshot_pose>, 64> m_pending{ };
		std::size_t m_next{ };
	};

	inline onshot_pose_queue pending_onshot_pose;

	struct backtrack_pose {
		std::uintptr_t pawn{ };
		std::uint32_t handle{ };
		float simulation_time{ };
		int count{ };
		std::array<history_matrix, 128> matrices{ };
		math::vector3 origin{ };
	};

	// Ignore pose animation and tiny network/interpolation shifts while standing.
	[[nodiscard]] inline bool visual_backtrack_separated( const math::vector3& current, const math::vector3& previous )
	{
		const auto delta = current - previous;
		const auto distance = delta.length_sqr( );
		return std::isfinite( distance ) && distance > 4.f && distance <= 128.f * 128.f;
	}

	// Reject incomplete spawn/teleport snapshots before they reach a scene
	// object: a single bad bone otherwise stretches the entire mesh across the map.
	[[nodiscard]] inline bool visual_pose_bounded( const std::array<history_matrix, 128>& matrices, int count, const math::vector3& origin )
	{
		if ( count <= 0 || count > int( matrices.size( ) ) ) return false;
		for ( int i = 0; i < count; ++i )
		{
			const auto& m = matrices[ i ];
			const math::vector3 p{ m[ 3 ], m[ 7 ], m[ 11 ] };
			const auto distance = ( p - origin ).length_sqr( );
			if ( !std::isfinite( distance ) || distance > 256.f * 256.f ) return false;
		}
		return true;
	}

	// Visuals can cross a network tick between publishing and rendering. Allow
	// a short visual-only margin without changing combat record validity.
	[[nodiscard]] inline bool visual_history_time_valid( float simulation_time, float current_time, int limit_ms )
	{
		if ( !std::isfinite( simulation_time ) || !std::isfinite( current_time ) || simulation_time <= 0.f ) return false;
		const auto age = current_time - simulation_time;
		return age >= -.05f && age <= std::clamp( float( limit_ms ) / 1000.f, 0.f, .45f ) + .05f;
	}

	// The command callback owns lag records; publish a complete batch so a
	// despawned player cannot leave a stale pose behind in the renderer.
	class backtrack_pose_mailbox {
	public:
		void publish( std::vector<backtrack_pose> poses )
		{
			std::lock_guard lock( m_mutex );
			const auto now = std::chrono::steady_clock::now( );
			std::vector<timed_pose> next;
			next.reserve( poses.size( ) );
			for ( auto& pose : poses ) next.push_back( { std::move( pose ), now } );
			m_poses = std::move( next );
		}
		[[nodiscard]] std::vector<backtrack_pose> snapshot( )
		{
			std::lock_guard lock( m_mutex );
			std::vector<backtrack_pose> result;
			const auto now = std::chrono::steady_clock::now( );
			for ( const auto& entry : m_poses ) if ( now - entry.seen <= std::chrono::milliseconds( 250 ) ) result.push_back( entry.pose );
			return result;
		}
		[[nodiscard]] std::optional<backtrack_pose> find( std::uint32_t handle )
		{
			std::lock_guard lock( m_mutex );
			const auto now = std::chrono::steady_clock::now( );
			const auto it = std::find_if( m_poses.begin( ), m_poses.end( ), [ handle, now ]( const auto& entry ) { return entry.pose.handle == handle && now - entry.seen <= std::chrono::milliseconds( 250 ); } );
			return it == m_poses.end( ) ? std::nullopt : std::optional<backtrack_pose>( it->pose );
		}
		[[nodiscard]] std::optional<std::array<math::vector3, 27>> skeleton_positions( std::uint32_t handle )
		{
			std::lock_guard lock( m_mutex );
			const auto now = std::chrono::steady_clock::now( );
			const auto it = std::find_if( m_poses.begin( ), m_poses.end( ), [ handle, now ]( const auto& entry ) { return entry.pose.handle == handle && now - entry.seen <= std::chrono::milliseconds( 250 ); } );
			if ( it == m_poses.end( ) ) return std::nullopt;
			std::array<math::vector3, 27> positions{};
			for ( int i = 0; i < std::min( it->pose.count, int( positions.size( ) ) ); ++i )
				positions[i] = { it->pose.matrices[i][3], it->pose.matrices[i][7], it->pose.matrices[i][11] };
			return positions;
		}
	private:
		struct timed_pose { backtrack_pose pose; std::chrono::steady_clock::time_point seen; };
		std::mutex m_mutex;
		std::vector<timed_pose> m_poses;
	};
	inline backtrack_pose_mailbox pending_backtrack_poses;
}
