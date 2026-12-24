
// ================================================================================
// Сурс взят из бота @imguisource_bot
// Подпишись на ImGui Source: t.me/ImGui_Source_FIXNEY
// Подпишись на shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/addresses/interface_data.hpp>
#include <span>
#include <string>
#include <vector>
namespace velocity::game {
	enum class interface_state {
		module_missing,
		build_mismatch,
		pending,
		invalid,
		available
	};
	struct interface_result {
		std::string module, name;
		interface_state state{ interface_state::module_missing };
		std::uintptr_t object{ }, vtable{ };
	};

	[[nodiscard]] std::vector<interface_result> inspect_interfaces(
		std::span<const linux_interface_data::binding> bindings = linux_interface_data::bindings );
	[[nodiscard]] std::vector<interface_result> inspect_services(
		std::span<const linux_interface_data::service_binding> bindings = linux_interface_data::services );
	[[nodiscard]] const char* state_name( interface_state state ) noexcept;

	[[nodiscard]] std::vector<interface_result> inspect_native_interfaces( std::span<const linux_interface_data::binding> bindings = linux_interface_data::bindings );
	void poll_interfaces( );
} // namespace velocity::game
