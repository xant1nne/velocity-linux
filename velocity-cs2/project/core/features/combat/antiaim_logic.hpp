#pragma once
#include <utilities/math/math.hpp>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace features::combat::antiaim_logic {
	enum class pitch_mode { none, down, up };
	enum class jitter_mode { off, center, offset, random, three_way };
	struct opponent {
		math::vector3 eye{}, forward{};
		bool valid{}, knife{}, visible{};
	};
	struct options {
		pitch_mode pitch{pitch_mode::none};
		bool at_target{}, avoid_backstab{}, compensate_roll{}, manual_back{};
		float custom_yaw{}, jitter_delta{};
		std::optional<float> spin_yaw;
		int manual_side{};
		std::optional<float> cover_yaw;
	};
	struct result { math::vector3 angles{}; float indicator_yaw{}; };
	struct surface_sample { float penetration{}, damage{ .16f }; std::uint16_t material{}; };
	inline float normalize_yaw(float yaw) { return std::remainder(yaw, 360.f); }
	// Deterministic per-tick jitter offset so prediction replays stay stable.
	inline float jitter_offset( jitter_mode mode, float range, std::uint64_t step )
	{
		if ( mode == jitter_mode::off || !std::isfinite( range ) ) return 0.f;
		const float clamped = std::clamp( range, -180.f, 180.f );
		if ( std::abs( clamped ) <= 1e-4f ) return 0.f;
		switch ( mode )
		{
		case jitter_mode::center:
			return ( step & 1ull ) ? ( clamped * 0.5f ) : ( -clamped * 0.5f );
		case jitter_mode::offset:
			return ( step & 1ull ) ? clamped : 0.f;
		case jitter_mode::three_way: {
			const auto phase = step % 3ull;
			return phase == 0ull ? ( -clamped * 0.5f ) : phase == 1ull ? 0.f : ( clamped * 0.5f );
		}
		case jitter_mode::random: {
			std::uint64_t x = step ^ 0x9e3779b97f4a7c15ull;
			x = ( x ^ ( x >> 30 ) ) * 0xbf58476d1ce4e5b9ull;
			x = ( x ^ ( x >> 27 ) ) * 0x94d049bb133111ebull;
			x ^= ( x >> 31 );
			const float unit = float( x & 0xffffffu ) / float( 0xffffffu ); // [0, 1]
			return ( unit - 0.5f ) * clamped;
		}
		default:
			return 0.f;
		}
	}
	// Use simulation time, so prediction replay does not advance the phase.
	inline std::optional<float> spin_angle( double time, float degrees_per_second )
	{
		if ( !std::isfinite( time ) || time < 0.0 || !std::isfinite( degrees_per_second ) ) return {};
		const double speed = std::clamp( degrees_per_second, 30.f, 1440.f );
		return float( std::remainder( std::fmod( time, 360.0 / speed ) * speed, 360.0 ) );
	}
	inline math::vector3 hide_shot_angles( const math::vector3& shot, const std::optional<math::vector3>& pose, int mode )
	{
		if ( !pose || !std::isfinite( pose->x ) || !std::isfinite( pose->y ) ) return shot;
		auto out = *pose;
		out.x = std::clamp( out.x, -89.f, 89.f );
		out.y = normalize_yaw( out.y );
		// Roll belongs to the spread solution and must survive a base-pose edit.
		out.z = shot.z;
		if ( mode == 1 ) out.y = normalize_yaw( shot.y + 180.f );
		if ( mode == 2 && std::abs( normalize_yaw( pose->y - shot.y ) ) <= 45.f )
			out.y = normalize_yaw(shot.y + 180.f);
		return out;
	}

	inline float penetration_remaining( float damage, float weapon_penetration, const surface_sample& entry, const surface_sample& exit, float thickness_sqr )
	{
		if ( !std::isfinite( damage ) || !std::isfinite( weapon_penetration ) || !std::isfinite( entry.penetration ) ||
			 !std::isfinite( exit.penetration ) || !std::isfinite( thickness_sqr ) ||
			 damage <= 0.f || weapon_penetration <= 0.f || thickness_sqr < 0.f ) return 0.f;
		if ( entry.penetration < .1f || exit.penetration < .1f ) return 0.f;

		float modifier = ( entry.penetration + exit.penetration ) * .5f;
		float damage_loss = entry.damage > 0.f ? entry.damage : .16f;
		if ( entry.material == 'Y' || entry.material == 'G' ) {
			modifier = 3.f;
			damage_loss = .05f;
		}
		else if ( entry.material == exit.material ) {
			if ( entry.material == 'W' || entry.material == 'U' ) modifier = 3.f;
			else if ( entry.material == 'L' ) modifier = 2.f;
		}

		const float lost = std::max( 0.f, damage * damage_loss + ( 3.75f / weapon_penetration ) * ( 3.f / modifier ) + thickness_sqr / ( 24.f * modifier ) );
		return std::isfinite( lost ) && lost < damage ? damage - lost : 0.f;
	}

	inline math::vector3 head_probe_offset( pitch_mode pitch, float yaw, float duck_amount )
	{
		math::vector3 forward{}, side{};
		math::helpers::angle_vectors_2d( yaw, forward, side );
		const float duck = std::clamp( std::isfinite( duck_amount ) ? duck_amount : 0.f, 0.f, 1.f );

		if ( pitch == pitch_mode::down ) return forward * 13.f + math::vector3{ 0.f, 0.f, -( 8.f - 2.f * duck ) };
		if ( pitch == pitch_mode::up ) return forward * -6.f + math::vector3{ 0.f, 0.f, -2.f };
		return forward * 4.f + math::vector3{ 0.f, 0.f, -2.f };
	}

	inline float applied_yaw( float yaw, bool compensate_roll )
	{
		return normalize_yaw( yaw + ( compensate_roll ? 33.f : 0.f ) );
	}

	inline constexpr float cover_solid_limit = 5.f;
	inline constexpr float cover_exposed_limit = 25.f;

	inline bool cover_is_exposed( std::optional<float> damage )
	{
		return damage && *damage >= cover_exposed_limit;
	}

	struct cover_latch {
		using clock = std::chrono::steady_clock;
		static constexpr auto acquire_delay = std::chrono::milliseconds( 20 );
		static constexpr auto switch_delay = std::chrono::milliseconds( 90 );

		std::optional<float> current_offset( ) const { return active; }

		std::optional<float> update( std::uint64_t local, std::uint32_t threat, std::optional<float> proposed,
									 float proposed_dmg, float active_dmg, float base_dmg, clock::time_point now )
		{
			if ( owner != local || ( threat && enemy && threat != enemy ) || now - last > std::chrono::milliseconds( 150 ) ) {
				owner = local;
				enemy = threat;
				active.reset( );
				pending.reset( );
				since = now;
				hold_until = {};
			}
			last = now;

			const auto same_offset = []( float a, float b ) {
				return std::abs( normalize_yaw( a - b ) ) < 5.f;
			};

			if ( active ) {
				if ( active_dmg >= base_dmg - 5.f || ( active_dmg >= cover_exposed_limit && !proposed ) ) {
					if ( proposed && proposed_dmg + 10.f < base_dmg && proposed_dmg < active_dmg ) {
						enemy = threat;
						active = proposed;
						pending.reset( );
						hold_until = now + std::chrono::milliseconds( 100 );
						return active;
					}
					active.reset( );
					pending.reset( );
					hold_until = {};
					return std::nullopt;
				}
				if ( !proposed ) {
					pending.reset( );
					if ( now < hold_until ) return active;
					active.reset( );
					return std::nullopt;
				}
				if ( same_offset( *proposed, *active ) ) {
					enemy = threat;
					pending.reset( );
					hold_until = now + std::chrono::milliseconds( 100 );
					return active;
				}
				if ( active_dmg >= cover_exposed_limit && proposed_dmg + 15.f < active_dmg ) {
					enemy = threat;
					active = proposed;
					pending.reset( );
					hold_until = now + std::chrono::milliseconds( 100 );
					return active;
				}
				if ( proposed_dmg + 12.f < active_dmg ) {
					if ( !pending || !same_offset( *pending, *proposed ) || enemy != threat ) {
						pending = proposed;
						enemy = threat;
						since = now;
					}
					else if ( now - since >= switch_delay ) {
						active = proposed;
						pending.reset( );
						hold_until = now + std::chrono::milliseconds( 100 );
						return active;
					}
				}
				else {
					pending.reset( );
					hold_until = now + std::chrono::milliseconds( 100 );
				}
				return active;
			}

			if ( !proposed ) {
				pending.reset( );
				return std::nullopt;
			}
			if ( base_dmg >= cover_exposed_limit && ( proposed_dmg < base_dmg * 0.65f || proposed_dmg + 15.f < base_dmg ) ) {
				enemy = threat;
				active = proposed;
				pending.reset( );
				hold_until = now + std::chrono::milliseconds( 100 );
				return active;
			}
			if ( !pending || !same_offset( *pending, *proposed ) || enemy != threat ) {
				pending = proposed;
				enemy = threat;
				since = now;
				return std::nullopt;
			}
			if ( now - since >= acquire_delay ) {
				active = proposed;
				pending.reset( );
				hold_until = now + std::chrono::milliseconds( 100 );
				return active;
			}
			return std::nullopt;
		}

		std::uint64_t owner{};
		std::uint32_t enemy{};
		std::optional<float> active{}, pending{};
		clock::time_point since{}, hold_until{}, last{};
	};

	inline result select(const math::vector3& view, const math::vector3& eye, std::span<const opponent> enemies, const options& cfg) {
		result out; out.angles = view; out.angles.z = 0.f;
		if (cfg.pitch == pitch_mode::down) out.angles.x = 89.f;
		else if (cfg.pitch == pitch_mode::up) out.angles.x = -89.f;
		float closest = std::numeric_limits<float>::infinity();
		float threat = std::numeric_limits<float>::infinity();
		std::optional<float> knife_yaw, threat_yaw;
		for (const auto& enemy : enemies) {
			if (!enemy.valid) continue;
			const auto delta = enemy.eye - eye;
			const float distance = delta.length();
			if (!std::isfinite(distance) || distance < .001f) continue;
			const auto angle = math::helpers::calculate_angle(eye, enemy.eye);
			if (cfg.avoid_backstab && enemy.knife && delta.length_2d() < 350.f && delta.length_2d() < closest) {
				closest = delta.length_2d(); knife_yaw = angle.y;
			}
			if (!cfg.at_target) continue;
			const auto fov = math::helpers::angle_distance(view, angle);
			const auto toward_us = (-delta) / distance;
			const auto score = fov*4.f + distance*.01f - std::clamp(enemy.forward.dot(toward_us),-1.f,1.f)*25.f - (enemy.visible ? 15.f : 0.f);
			if (std::isfinite(score) && score < threat) { threat=score; threat_yaw=angle.y-180.f; }
		}
		if (knife_yaw) { out.indicator_yaw=normalize_yaw(*knife_yaw); out.angles.y=out.indicator_yaw; return out; }
		float yaw = cfg.spin_yaw.value_or( cfg.at_target ? threat_yaw.value_or(view.y-180.f) : view.y+cfg.custom_yaw );
		if ( cfg.manual_side ) yaw += std::clamp( cfg.manual_side, -1, 1 ) * 90.f;
		else if ( cfg.manual_back ) yaw = view.y + 180.f;
		else if ( cfg.cover_yaw ) yaw = *cfg.cover_yaw;
		if ( !cfg.spin_yaw && std::isfinite( cfg.jitter_delta ) ) yaw += cfg.jitter_delta;
		out.indicator_yaw=normalize_yaw(yaw);
		out.angles.y = applied_yaw( yaw, cfg.compensate_roll );
		return out;
	}
	inline bool safe_for_pose(bool enabled, bool alive, bool frozen, bool cinematic, bool action, bool restricted_move) {
		return enabled && alive && !frozen && !cinematic && !action && !restricted_move;
	}
	inline std::optional<math::vector2> correct_movement(float old_yaw, float new_yaw, float forward, float left) {
		if (!std::isfinite(old_yaw) || !std::isfinite(new_yaw) || !std::isfinite(forward) || !std::isfinite(left)) return {};
		if (std::abs(std::remainder(old_yaw - new_yaw, 360.f)) <= 1e-4f)
			return math::vector2{std::abs(forward) < 1e-5f ? 0.f : forward, std::abs(left) < 1e-5f ? 0.f : left};
		math::vector3 old_forward{}, old_right{}, new_forward{}, new_right{};
		math::helpers::angle_vectors_2d(old_yaw,old_forward,old_right);
		math::helpers::angle_vectors_2d(new_yaw,new_forward,new_right);
		const auto world=old_forward*forward+old_right*left;
		const float out_f = new_forward.dot(world);
		const float out_l = new_right.dot(world);
		return math::vector2{std::abs(out_f) < 1e-5f ? 0.f : out_f, std::abs(out_l) < 1e-5f ? 0.f : out_l};
	}
}
