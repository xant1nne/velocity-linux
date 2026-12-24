
// ================================================================================
// Эксклюзив от @imguisource_bot
// Канал: @ImGui_Source_FIXNEY (ImGui Source)
// Резерв: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
namespace velocity::game {
	struct camera_view_layout { std::uint32_t view{}, fov{}, aspect{}, flags{}; std::uint8_t aspect_mask{}; std::uint32_t origin{}, angles{}; };
	struct camera_binding {
		std::uintptr_t base{}, object{}, vtable{}, setup{}, matrix{};
		std::uint32_t scene_node{}, node_origin{};
		std::uint32_t slots{}, setup_slot{};
		camera_view_layout layout;
	};
	[[nodiscard]] std::optional<camera_view_layout> decode_camera_layout( std::span<const std::byte> prefix, std::span<const std::byte> projection, std::span<const std::byte> setup );
	[[nodiscard]] std::optional<camera_view_layout> decode_camera_vectors( const camera_view_layout&, std::span<const std::byte> projection, std::span<const std::byte> angles, std::span<const std::byte> setup );
	[[nodiscard]] std::optional<camera_binding> discover_camera_binding( const memory::module& module );
}
