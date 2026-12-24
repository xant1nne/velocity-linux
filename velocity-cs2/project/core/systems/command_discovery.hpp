
// ================================================================================
// Community links:
// - @imguisource_bot
// - @ImGui_Source_FIXNEY (ImGui Source)
// - @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <core/systems/commands.hpp>
#include <core/systems/command_protobuf.hpp>
#include <core/systems/input_angles.hpp>

namespace velocity::game {
	struct command_bindings {
		std::uintptr_t base{}, manager_storage{}, movement_vtable{}, command_size{};
		std::uintptr_t create_move{}, restore{}, finalize{}, setup{}, validate{}, validate_call{};
		std::uint32_t create_slot{}, restore_slot{}, finalize_slot{}, setup_slot{}, held_buttons{};
		command_protobuf_bindings protobuf;
		command_layout layout;
		input_angle_binding input;
	};
	[[nodiscard]] std::optional<command_ring_layout> decode_command_ring( std::span<const std::byte> index, std::span<const std::byte> head, std::span<const std::byte> kind );
	[[nodiscard]] std::optional<std::uint32_t> decode_held_buttons_offset( std::span<const std::byte> code );
	[[nodiscard]] std::optional<std::uintptr_t> command_secondary_vtable( const memory::module& module, std::uintptr_t primary, std::span<const std::byte> initializer, std::uintptr_t address );
	[[nodiscard]] std::optional<command_bindings> discover_command_bindings( const memory::module& module );
}
