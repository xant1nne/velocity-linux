#pragma once
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <deque>
#include <limits>
#include <mutex>
#include <string>
#include <vector>
#include <format>
#include <core/systems/hitboxes.hpp>
#include <core/features/misc/shot_geometry.hpp>
#include <utilities/debug_log.hpp>

namespace features::misc {
	class shot_log_queue {
		using clock = std::chrono::steady_clock;
		struct shot {
			int command{}, expected{};
			std::uintptr_t target{};
			clock::time_point time{}, impact_time{};
			std::uint64_t fire_id{};
			bool committed{}, hurt{}, reported{};
			shot_geometry geometry{};
			math::vector3 impact{}, ray_impact{};
			float impact_distance{ std::numeric_limits<float>::infinity( ) }, farthest_impact{};
			int impact_count{};
		};
		std::mutex mutex_;
		std::deque<shot> shots_;
		std::deque<std::string> messages_;
		std::uint64_t fire_id_{};

		shot* active_shot( clock::time_point now )
		{
			if ( !fire_id_ ) return nullptr;

			for ( auto it = shots_.rbegin( ); it != shots_.rend( ); ++it )
				if ( it->fire_id == fire_id_ && it->committed && !it->hurt && !it->reported &&
					 now - it->time < std::chrono::seconds( 2 ) ) return &*it;

			return nullptr;
		}

		void settle( clock::time_point now ) {
			for ( auto& s : shots_ ) {
				const bool impact_settled = s.impact_time != clock::time_point{} && now - s.impact_time >= std::chrono::milliseconds(250);
				const bool timed_out = now - s.time >= std::chrono::seconds(2);
				if ( s.committed && !s.hurt && !s.reported ) {
					if ( s.fire_id && ( impact_settled || timed_out ) ) {
						const auto ray_point = s.farthest_impact > .1f ? s.ray_impact : s.impact;
						const auto* reason = s.impact_time != clock::time_point{}
							? classify_shot( s.geometry, ray_point, s.farthest_impact )
							: "event timeout";
						if ( s.geometry.valid )
							velocity::debug::log( "[rage] miss command=%d reason=%s fired=1 impacts=%d farthest=%.2f",
								s.command, reason, s.impact_count, s.farthest_impact );
						if ( messages_.size( ) >= 128 ) messages_.pop_front( );
						messages_.push_back( std::format( "missed due to {}", reason ) );
						s.reported = true;
					} else if ( !s.fire_id && timed_out ) {
						const auto* reason = "unregistered shot";
						if ( s.geometry.valid )
							velocity::debug::log( "[rage] miss command=%d reason=%s fired=0 impacts=0 farthest=0.00",
								s.command, reason );
						if ( messages_.size( ) >= 128 ) messages_.pop_front( );
						messages_.push_back( std::format( "missed due to {}", reason ) );
						s.reported = true;
					}
				}
			}
			while ( !shots_.empty( ) && now - shots_.front( ).time >= std::chrono::seconds( 2 ) ) shots_.pop_front( );
		}
	public:
		struct hurt_result { int expected{ -1 }; const char* reason{ "unknown" }; };
		void stage( int command, std::uintptr_t target, int expected ) {
			std::lock_guard lock( mutex_ );
			if ( shots_.size() >= 128 ) shots_.pop_front();
			shots_.push_back( { command, expected, target, clock::now() } );
		}
		void stage( int command, std::uintptr_t target, int expected, const shot_geometry& geometry ) {
			std::lock_guard lock( mutex_ );
			if ( shots_.size() >= 128 ) shots_.pop_front();
			shot value; value.command=command; value.expected=expected; value.target=target; value.time=clock::now(); value.geometry=geometry;
			shots_.push_back( std::move(value) );
		}
		void commit( int command, bool success ) {
			std::lock_guard lock( mutex_ );
			for ( auto& s : shots_ ) if ( s.command == command ) {
				s.committed = success;
				if (s.geometry.valid) velocity::debug::log("[rage] commit command=%d accepted=%d",command,int(success));
				return;
			}
		}
		void note_prediction_error( int command, bool mismatch ) {
			if ( !mismatch ) return;
			std::lock_guard lock( mutex_ );
			for ( auto& s : shots_ ) if ( s.command == command ) { s.geometry.prediction_error = true; break; }
		}
		void tick( ) {
			std::lock_guard lock( mutex_ );
			settle( clock::now( ) );
		}
		void tick( clock::time_point now ) {
			std::lock_guard lock( mutex_ );
			settle( now );
		}
		void fire( )
		{
			std::lock_guard lock( mutex_ );
			const auto now = clock::now( );
			++fire_id_;
			for ( auto it = shots_.rbegin( ); it != shots_.rend( ); ++it )
			{
				if ( !it->committed || it->fire_id || it->reported || now - it->time >= std::chrono::milliseconds( 350 ) ) continue;
				it->fire_id = fire_id_;
				if (it->geometry.valid) velocity::debug::log("[rage] weapon_fire command=%d",it->command);
				return;
			}
		}

		void impact( const math::vector3& point )
		{
			if ( !std::isfinite( point.x ) || !std::isfinite( point.y ) || !std::isfinite( point.z ) ) return;

			std::lock_guard lock( mutex_ );
			const auto now = clock::now( );
			auto* shot = active_shot( now );
			if ( !shot ) return;

			if ( shot->impact_time == clock::time_point{} ) {
				shot->impact_time = now;
				if (shot->geometry.valid)
					velocity::debug::log("[rage] bullet_impact command=%d position=(%.2f, %.2f, %.2f)",shot->command,point.x,point.y,point.z);
			}
			++shot->impact_count;
			const auto distance = shot->geometry.valid ? ( point - shot->geometry.target ).length_sqr( ) : 0.f;
			if ( std::isfinite( distance ) && distance < shot->impact_distance )
			{
				shot->impact = point;
				shot->impact_distance = distance;
			}
			if ( shot->geometry.valid )
			{
				const auto length = ( point - shot->geometry.eye ).length( );
				if ( std::isfinite( length ) && length > shot->farthest_impact )
				{
					shot->farthest_impact = length;
					shot->ray_impact = point;
				}
			}
		}
		hurt_result hurt( std::uintptr_t target, int actual, int damage, int remaining_health )
		{
			std::lock_guard lock( mutex_ );
			if ( auto* it = active_shot( clock::now( ) ); it && it->target == target )
			{
				it->hurt = true;
				const char* reason = "unknown";
				if ( it->expected != actual ) {
					if ( it->geometry.prediction_error ) reason = "prediction error";
					else if ( it->impact_time != clock::time_point{} && it->geometry.expected_hitbox >= 0 ) {
						const auto ray_point = it->farthest_impact > .1f ? it->ray_impact : it->impact;
						auto expected_geometry = it->geometry;
						expected_geometry.hitboxes.count = 0;
						for ( const auto& box : it->geometry.hitboxes ) if ( box.index == it->geometry.expected_hitbox )
							expected_geometry.hitboxes.entries[ expected_geometry.hitboxes.count++ ] = box;
						reason = classify_shot( expected_geometry, ray_point, it->farthest_impact );
					}
				}
				if ( it->geometry.valid ) {
					if ( it->expected != actual )
						velocity::debug::log( "[rage] player_hurt command=%d hitgroup=%d expected_hitgroup=%d damage=%d remaining_hp=%d reason=%s",
							it->command, actual, it->expected, damage, remaining_health, reason );
					else
						velocity::debug::log( "[rage] player_hurt command=%d hitgroup=%d damage=%d remaining_hp=%d",
							it->command, actual, damage, remaining_health );
				}
				return { it->expected != actual ? it->expected : -1, reason };
			}
			return {};
		}
		std::vector<std::string> drain() {
			std::lock_guard lock( mutex_ );
			settle( clock::now( ) );
			std::vector<std::string> result;
			while ( !messages_.empty() ) { result.push_back( std::move(messages_.front()) ); messages_.pop_front(); }
			return result;
		}
	};
	inline shot_log_queue g_shot_logs;
}
