#pragma once
#include <core/systems/command_mutation.hpp>
namespace velocity::game {
	struct command_protobuf_bindings {
		command_functions functions;
		command_functions::allocate_fn allocate_base{}, allocate_angles{}, allocate_vector{}, allocate_interp{}, allocate_cl_interp{};
		std::uintptr_t vector_vtable{}, interp_vtable{}, cl_interp_vtable{};
		std::uintptr_t delete_base{};
	};
	[[nodiscard]] std::optional<command_protobuf_bindings> discover_command_protobuf( const memory::module& module );
}
