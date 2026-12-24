
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
#include <map>
#include <optional>
#include <string>
namespace velocity::game {
	struct native_render_layout {
		std::map<std::string, std::uintptr_t, std::less<>> slots;
		std::uintptr_t device_root{ }, manager_root{ }, device_vtable{ }, manager_vtable{ };
		std::uint32_t instance_offset{ }, device_offset{ }, physical_offset{ }, queue_offset{ }, family_offset{ };
	};

	[[nodiscard]] std::map<std::string, std::uintptr_t, std::less<>> discover_vulkan_slots( const memory::module& );

	[[nodiscard]] std::optional<native_render_layout> discover_native_renderer( const memory::module& );
} // namespace velocity::game
