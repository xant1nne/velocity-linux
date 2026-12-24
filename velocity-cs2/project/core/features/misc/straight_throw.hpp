
// ================================================================================
// Наш телеграм бот: t.me/imguisource_bot
// Наш канал ImGui Source: t.me/ImGui_Source_FIXNEY
// Второй канал shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>

namespace features::misc::straight_throw {
	inline constexpr float velocity_inherit = 1.25f;

	[[nodiscard]] inline float throw_speed( float strength, float weapon_velocity )
	{
		return ( strength * .7f + .3f ) * std::clamp( weapon_velocity * .9f, 15.f, 750.f );
	}

	[[nodiscard]] inline math::vector3 throw_forward( math::vector3 view )
	{
		const float pitch = ( view.x - ( 90.f - std::abs( view.x ) ) / 9.f ) * std::numbers::pi_v<float> / 180.f;
		const float yaw = std::remainder( view.y, 360.f ) * std::numbers::pi_v<float> / 180.f;
		return { std::cos( pitch ) * std::cos( yaw ), std::cos( pitch ) * std::sin( yaw ), -std::sin( pitch ) };
	}

	// A constant-velocity prediction is only usable after two consecutive
	// intervals with the same movement input and nearly the same velocity.
	class ground_velocity {
	public:
		void reset( ) { *this = {}; }

		[[nodiscard]] std::optional<math::vector3> sample( std::uint64_t player, std::uint32_t weapon, int sequence,
														   math::vector3 velocity, std::uint64_t directions, float yaw,
														   bool releasing = false )
		{
			const float speed = velocity.length_sqr( );
			if ( !std::isfinite( speed ) || speed < 1.f || speed > 1'000'000.f || std::abs( velocity.z ) > 2.f ||
				 !std::isfinite( yaw ) )
			{
				reset( );
				return {};
			}
			const bool same_session = player == player_ && weapon == weapon_;
			const bool same_input = same_session && directions == directions_ &&
									std::abs( std::remainder( yaw - yaw_, 360.f ) ) < 1.f;
			// During a release, continue to use the latest velocity while the
			// same input remains held. Larger changes (landing or collision)
			// invalidate the prediction.
			const float limit = releasing && release_ ? 24.f : 4.f;
			const bool steady = same_input && ( velocity - velocity_ ).length_sqr( ) <= limit * limit;
			if ( same_session && sequence == sequence_ )
				return steady && intervals_ >= 2 ? std::optional{ velocity_ } : std::nullopt;

			intervals_ = steady && std::int64_t( sequence ) - sequence_ == 1 ? std::min( intervals_ + 1, 2 ) : 0;
			player_ = player;
			weapon_ = weapon;
			sequence_ = sequence;
			velocity_ = velocity;
			directions_ = directions;
			yaw_ = yaw;
			release_ = releasing && intervals_ >= 2;
			return intervals_ >= 2 ? std::optional{ velocity } : std::nullopt;
		}

	private:
		std::uint64_t player_{};
		std::uint32_t weapon_{};
		int sequence_{ -1 }, intervals_{};
		math::vector3 velocity_{};
		std::uint64_t directions_{};
		float yaw_{};
		bool release_{};
	};

	// The caller must supply velocity predicted for the actual release command.
	// No game state is read or modified by this calculation.
	[[nodiscard]] inline std::optional<math::vector3> corrected_angles(
		math::vector3 view, math::vector3 velocity, float strength, float weapon_velocity )
	{
		const auto finite = []( const math::vector3& v ) {
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
		};
		if ( !finite( view ) || !finite( velocity ) || !std::isfinite( strength ) ||
			 !std::isfinite( weapon_velocity ) || weapon_velocity <= 0 || velocity.length_sqr( ) < 1.f ) return {};
		strength = std::clamp( strength, 0.f, 1.f );
		if ( std::abs( strength - .5f ) <= .1f ) strength = .5f;
		const float speed = throw_speed( strength, weapon_velocity );
		if ( !std::isfinite( speed ) || speed <= 0 ) return {};
		view.x = std::remainder( view.x, 360.f );
		if ( view.x < -90.f || view.x > 90.f ) return {};
		const auto desired = throw_forward( view );
		const auto inherited = velocity * velocity_inherit;
		const float along = inherited.dot( desired );
		const auto perpendicular = inherited - desired * along;
		const float squared = perpendicular.length_sqr( );
		if ( !std::isfinite( squared ) || squared >= speed * speed ) return {};
		const float total = along + std::sqrt( speed * speed - squared );
		if ( !std::isfinite( total ) || total <= 0.f ) return {};
		auto direction = ( desired * total - inherited ) * ( 1.f / speed );
		const float length = direction.length( );
		if ( !finite( direction ) || !std::isfinite( length ) || length < .001f ) return {};
		direction = direction * ( 1.f / length );
		const float corrected_pitch = -std::asin( std::clamp( direction.z, -1.f, 1.f ) ) * 180.f / std::numbers::pi_v<float>;
		const float corrected_yaw = std::atan2( direction.y, direction.x ) * 180.f / std::numbers::pi_v<float>;
		float input_pitch = corrected_pitch;
		for ( int i = 0; i < 16; ++i ) input_pitch = corrected_pitch + ( 90.f - std::abs( input_pitch ) ) / 9.f;
		// Clamping would silently yield a throw in a different direction.
		if ( !std::isfinite( input_pitch ) || !std::isfinite( corrected_yaw ) || input_pitch < -89.f || input_pitch > 89.f ) return {};
		return math::vector3{ input_pitch, corrected_yaw, 0.f };
	}

	struct launch {
		math::vector3 direction, velocity;
	};

	[[nodiscard]] inline launch preview_launch( math::vector3 view, math::vector3 velocity, float strength,
												float weapon_velocity, std::optional<math::vector3> predicted = {} )
	{
		if ( predicted )
		{
			if ( const auto corrected = corrected_angles( view, *predicted, strength, weapon_velocity ) )
			{
				view = *corrected;
				velocity = *predicted;
			}
		}
		strength = std::clamp( strength, 0.f, 1.f );
		if ( std::abs( strength - .5f ) <= .1f ) strength = .5f;
		const auto forward = throw_forward( view );
		return { forward, forward * throw_speed( strength, weapon_velocity ) + velocity * velocity_inherit };
	}
}
