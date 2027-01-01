#pragma once
#include <core/features/movement/movement.hpp>
#include <utilities/math/math.hpp>
#include <chrono>
#include <cstdint>
#include <vector>

namespace features::movement::helper {
	enum class spot_kind : std::uint8_t {
		pixelsurf = 0,
		edgebug = 1,
		headsurf = 2,
		walltech = 3
	};

	struct helper_segment {
		spot_kind kind{ spot_kind::pixelsurf };
		math::vector3 a{ };
		math::vector3 b{ };
		math::vector3 center{ };
		std::chrono::steady_clock::time_point seen_at{ };
	};

	// Incremental, time-budgeted geometry scanner called from commands.cpp (game thread).
	void poll_scan( const math::vector3& origin, float standable_normal,
		contact_trace query, std::uintptr_t context );

	void clear( );

	// Render-thread helpers (called from visuals.cpp).
	[[nodiscard]] bool has_active_segments( ) noexcept;
	[[nodiscard]] std::vector<helper_segment> snapshot_segments( );
} // namespace features::movement::helper
