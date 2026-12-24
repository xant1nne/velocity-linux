
// ================================================================================
// Telegram: @imguisource_bot | Join ImGui Source (t.me/ImGui_Source_FIXNEY) & shit src 🧨 (t.me/il2cpp_src)
// ================================================================================

#pragma once
#include <core/systems/tracing.hpp>
#include <array>
#include <cstddef>

namespace velocity::game {

	struct alignas( 16 ) trace_ray_wire {
		math::vector3 mins{ }, maxs{ };
		std::array<std::byte, 16> internal{ };
		std::uint8_t type{ };
		std::array<std::byte, 7> padding{ };
	};
	struct alignas( 16 ) trace_result_wire {
		std::uintptr_t surface{ }, hit_entity{ }, hitbox{ };
		std::array<std::byte, 0x60> internal{ };
		math::vector3 start{ }, end{ }, normal{ }, position{ };
		float distance{ }, fraction{ 1.f };
		std::array<std::byte, 8> identifiers{ };
		std::uint16_t part{ };
		std::uint8_t shape{ }, all_solid{ }, position_flag{ };
		std::array<std::byte, 3> padding{ };
	};


	// Valid for a single synchronous group of traces on the caller's thread.
	[[nodiscard]] std::optional<trace_backend> acquire_trace_backend( );
	struct alignas(16) trace_line_batch {
		trace_backend backend{};
		std::array<std::uint64_t, 2> before{};
		alignas(16) std::array<std::byte, 0x50> filter{};
		std::array<std::uint64_t, 2> after{};
		std::array<std::byte, 0x50> initial{};
		std::uintptr_t skip{};
		std::uint64_t mask{};
		std::uint8_t layer{};
		bool reusable{};
	};
	[[nodiscard]] bool prepare_trace_line_batch( trace_line_batch&, const trace_backend&, std::uintptr_t skip, std::uint64_t mask, std::uint8_t layer );
	[[nodiscard]] std::optional<trace_result> execute_trace_line_batch( trace_line_batch&, const math::vector3& start, const math::vector3& end );

	[[nodiscard]] std::optional<trace_result> execute_trace( const trace_backend&, const trace_ray_wire&,
															 const math::vector3& start, const math::vector3& end,
															 std::uintptr_t skip_entity, std::uint64_t mask,
															 std::uint8_t layer );
} // namespace velocity::game
