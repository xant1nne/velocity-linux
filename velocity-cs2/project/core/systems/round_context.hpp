
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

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
