
// ================================================================================
// TG Project: @imguisource_bot
// Main: @ImGui_Source_FIXNEY - ImGui Source
// Additional: @il2cpp_src - shit src 🧨
// ================================================================================

#pragma once
#include <cstdint>
#include <span>
namespace systems::materials {
	void request( );
	void poll( );
	void request_skybox( int id );
	[[nodiscard]] std::span<const char* const> skybox_names();
	[[nodiscard]] std::uintptr_t skybox_binding( int id );
	[[nodiscard]] std::uintptr_t find( int id );
	[[nodiscard]] std::uintptr_t find_colored( int id, std::uint32_t color );
}
