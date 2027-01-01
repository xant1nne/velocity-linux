#pragma once
#include <utilities/math/math.hpp>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace features::movement::feedback {
	enum class tech_kind : std::uint8_t {
		edgebug = 0,
		pixelsurf = 1,
		bhop = 2,
		jumpbug = 3,
		texturebug = 4,
		risebug = 5,
		headsurf = 6
	};

	struct ps_visual_snapshot {
		bool has_ledge{ false };
		math::vector3 ledge_a{ };
		math::vector3 ledge_b{ };
		bool surfing{ false };
		std::vector<math::vector3> surf_trail;
		std::chrono::steady_clock::time_point updated_at{ };
		std::chrono::steady_clock::time_point trail_until{ };
	};

	// Published from pixel_surf on the game thread (thread-safe).
	void publish_ps_ledge( const math::vector3& a, const math::vector3& b, bool surfing, const math::vector3& feet );
	void clear_ps_ledge( );

	// Called every tick on the game thread to detect real EB / PS / Bhop / JB hits.
	void observe_tick( int command_number, bool on_ground, const math::vector3& origin,
		const math::vector3& velocity, float gravity, bool eb_predicted, bool ps_surfing,
		bool jb_fired, bool bhop_fired );

	// Explicit hit trigger for texturebug / risebug / headsurf / manual callers.
	void report_hit( tech_kind kind, float speed_2d, float detail_a = 0.f, float detail_b = 0.f, int count = 1 );

	// Main-thread poll (drains queued CS2 chat messages safely on main/game thread).
	void poll_main_thread( );

	// Render-thread helpers (called inside draw_game_visuals / visuals_active).
	[[nodiscard]] bool has_active_visuals( ) noexcept;
	[[nodiscard]] ps_visual_snapshot snapshot_ps_visuals( );
	void draw_screen_effects( );
} // namespace features::movement::feedback
