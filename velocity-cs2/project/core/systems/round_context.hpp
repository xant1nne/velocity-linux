#pragma once
#include <core/systems/entities.hpp>
#include <utilities/memory/memory.hpp>
namespace velocity::game {
	struct round_context_binding {
		std::uintptr_t clock_storage{};
		std::uint32_t clock_offset{}, tick_offset{};
		rules_layout rules;
	};
	[[nodiscard]] std::optional<round_context_binding> discover_round_clock( const memory::module& module );
	[[nodiscard]] std::optional<round_context_binding> discover_round_context( const memory::module& module );
	void poll_round_context( );
	[[nodiscard]] std::optional<float> current_round_time( );
	[[nodiscard]] std::uintptr_t current_global_vars( );
	[[nodiscard]] std::optional<rules_frame> current_round_rules( const entity_view& entities );
}
