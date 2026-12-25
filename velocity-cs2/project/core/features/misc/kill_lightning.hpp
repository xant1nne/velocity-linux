#pragma once

#include <utilities/math/math.hpp>
#include <array>
#include <chrono>
#include <cstdint>

namespace xdraw {
	struct draw_list;
	struct color;
}

namespace features::misc::kill_lightning {
	using clock = std::chrono::steady_clock;
	inline constexpr float contact_delay = 8.f / 60.f;
	inline constexpr float lifetime = contact_delay + .48f;

	struct strike {
		float time;
		clock::time_point started;
		std::uint32_t pawn;
		std::array<math::vector3, 129> channel;
		struct fork {
			std::array<math::vector3, 17> path;
			std::array<math::vector3, 9> twig;
			unsigned root, junction;
		};
		std::array<fork, 11> forks;
		std::array<math::vector3, 14> sparks;
		bool contact_sent{ false };

		strike( math::vector3 target, float start, std::uint32_t owner, std::uint32_t seed, clock::time_point frame );

		[[nodiscard]] float age_at( clock::time_point frame ) const
		{
			return std::chrono::duration<float>( frame - started ).count( );
		}
		void draw( xdraw::draw_list& list, float age, xdraw::color tint, float ring_radius = 0.f, bool sky = false ) const;

		// Consume the contact event once, including when a frame is skipped.
		[[nodiscard]] bool consume_contact( float age )
		{
			if ( contact_sent || age < contact_delay ) return false;
			contact_sent = true;
			return true;
		}
	};
}
