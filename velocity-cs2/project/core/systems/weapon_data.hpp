
// ================================================================================
// >> TG BOT: @imguisource_bot
// >> CHANNEL: @ImGui_Source_FIXNEY (ImGui Source)
// >> BACKUP: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>

namespace velocity::game {
	struct vdata_accessor {
		std::uint32_t pointer{}, member{};
	};
	[[nodiscard]] std::optional<vdata_accessor> decode_vdata_accessor( std::span<const std::byte> code );
	[[nodiscard]] std::optional<std::uint32_t> resolve_vdata_offset( const memory::module& module, std::uintptr_t table, std::span<const std::uint32_t> members, std::uint32_t entity_size );
	[[nodiscard]] std::optional<std::uint32_t> discover_weapon_vdata_offset( const memory::module& module );
}
