
// ================================================================================
// Release channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Second channel: t.me/il2cpp_src (shit src 🧨)
// Telegram bot: t.me/imguisource_bot
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <utilities/memory/memory.hpp>

namespace velocity::game {
	struct entity_bindings {
		std::uintptr_t base{}, storage{}, system_vtable{}, add{}, remove{};
		std::uint32_t add_slot{}, remove_slot{};
		entity_layout identities;
		player_layout player;
	};
	[[nodiscard]] bool valid_entity_layout( const entity_layout& layout );
	[[nodiscard]] std::optional<entity_layout> decode_entity_layout( std::span<const std::byte> handle, std::span<const std::byte> index );
	[[nodiscard]] std::optional<entity_bindings> discover_entity_bindings( const memory::module& module );
}
