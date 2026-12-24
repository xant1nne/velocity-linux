
// ================================================================================
// ##################################################
// # Bot: t.me/imguisource_bot
// # Main: t.me/ImGui_Source_FIXNEY (ImGui Source)
// # Two: t.me/il2cpp_src (shit src 🧨)
// ##################################################
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <cstdint>
#include <optional>

namespace velocity::game {
	struct trace_ray_wire;
	struct trace_result_wire;
	struct trace_backend {
		using filter_fn = void ( * )( void*, std::uintptr_t, std::uint64_t, std::uint8_t );
		using shape_fn = bool ( * )( std::uintptr_t, const trace_ray_wire*, const math::vector3*, const math::vector3*, const void*, trace_result_wire* );
		std::uintptr_t manager{ }, filter_vtable{ };
		filter_fn make_filter{ };
		shape_fn query{ };
	};

	struct native_bullet_context {
		trace_backend backend;
		std::uintptr_t allocator{}, free_fn{};
	};

	[[nodiscard]] std::optional<native_bullet_context> prepare_native_bullet_context( );

	struct native_bullet_observation {
		int status{}, hitgroup{}, hitbox{-1};
		float damage{};
		bool penetrated{};

		[[nodiscard]] bool matches_hit( int expected_group, bool through_wall ) const
		{
			return status == 0 && hitgroup == expected_group && penetrated == through_wall;
		}
	};
	// Experimental diagnostic only. An empty result means that bindings or
	// runtime validation failed; it must not be treated as an ordinary miss.
	[[nodiscard]] std::optional<native_bullet_observation> observe_native_bullet( int command, const math::vector3& start, const math::vector3& end, std::uintptr_t shooter, std::uint32_t target_handle, int shooter_team, float damage, float penetration, float range_modifier, float range, const native_bullet_context* context = nullptr );
	struct trace_result {
		std::uintptr_t hit_entity{ };
		math::vector3 end{ }, normal{ };
		float fraction{ 1.f };
		bool hit{ }, all_solid{ };
		std::uintptr_t surface{};
		bool position_flag{};
	};

	void update_tracing( );
	[[nodiscard]] bool tracing_bound( );
	[[nodiscard]] std::optional<trace_result> trace_player_bbox( const math::vector3& start, const math::vector3& end,
																 const math::vector3& mins, const math::vector3& maxs,
																 std::uintptr_t pawn );
	[[nodiscard]] std::optional<trace_result> trace_line( const math::vector3& start, const math::vector3& end,
														  std::uintptr_t skip_entity = 0, std::uint64_t mask = 0x1c3003,
														  std::uint8_t layer = 4 );
	[[nodiscard]] std::optional<trace_result> trace_hull( const math::vector3& start, const math::vector3& end,
														  const math::vector3& mins, const math::vector3& maxs,
														  std::uintptr_t skip_entity = 0, std::uint64_t mask = 0x1c3003,
														  std::uint8_t layer = 4 );
} // namespace velocity::game
