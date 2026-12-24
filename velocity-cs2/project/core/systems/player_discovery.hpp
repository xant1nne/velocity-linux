
// ================================================================================
// Telegram bot: t.me/imguisource_bot
// Telegram channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Telegram channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/features/esp/visuals.hpp>
#include <utilities/memory/memory.hpp>
namespace velocity::game {
	struct bone_layout { std::uint32_t cache{}, count{}, stride{}, position{}; };
	struct player_esp_layout {
		std::uintptr_t controller_vtable{}, pawn_vtable{};
		std::uint32_t pawn_handle{}, health{}, life{}, team{}, scene{}, origin{}, collision{}, mins{}, maxs{}, name{}, money_services{}, money{}, ping{}, armor{}, item_services{}, helmet{}, defuser{}, scoped{}, defusing{}, flash{}, weapon_services{}, active_weapon{}, vdata{}, clip{}, max_clip{}, weapon_name{};
		bone_layout bones;
	};
	[[nodiscard]] std::optional<bone_layout> decode_bone_layout( std::span<const std::byte> method, std::span<const std::byte> copy, std::span<const std::byte> stride, std::span<const std::byte> bias, std::span<const std::byte> position, std::span<const std::byte> advance, std::uint32_t model_offset, std::uint32_t model_size );
	[[nodiscard]] std::optional<bone_layout> discover_bone_layout( const memory::module& module );
	void poll_player_bindings( );
	[[nodiscard]] const player_esp_layout* current_player_bindings( );
	enum class player_frame_detail { full, combat };
	[[nodiscard]] std::optional<player_frame> read_player_frame( const entity_view& entities, const entity_record& controller, const player_esp_layout& layout, player_frame_detail detail = player_frame_detail::full );
}
