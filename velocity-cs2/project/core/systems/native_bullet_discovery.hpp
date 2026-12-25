#pragma once
#include <utilities/memory/memory.hpp>
#include <optional>

namespace velocity::game {
	struct native_bullet_bindings {
		std::uintptr_t create{}, process{}, create_call{}, process_call{};
		std::uint8_t contact_handle{}, contact_kind{}, contact_hitbox{};
	};
	// Discovers candidates only. The caller must not use these addresses until
	// all native ABI and allocation contracts have been validated.
	[[nodiscard]] std::optional<native_bullet_bindings> discover_native_bullet_candidates( const memory::module& module );
}
