
// ================================================================================
// Origin: @imguisource_bot
// Community:
//  - ImGui Source: @ImGui_Source_FIXNEY
//  - shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>

namespace velocity::game {
	struct player_trace_filter_layout {
		std::uintptr_t vtable{};
		std::uint32_t interacts_as{}, flags{};
	};
	struct trace_bindings {
		std::uintptr_t manager_storage{}, filter_vtable{}, filter_constructor{}, shape{};
		std::uintptr_t player_bbox{}, player_filter_vtable{}, player_mask{}, pawn_vtable{};
		std::uint32_t player_exclude{}, player_interacts_as{}, player_flags{};
	};
	[[nodiscard]] std::optional<player_trace_filter_layout> decode_player_trace_filter( std::span<const std::byte> code, std::uintptr_t address );
	[[nodiscard]] std::optional<trace_bindings> discover_trace_bindings( const memory::module& module );
}
