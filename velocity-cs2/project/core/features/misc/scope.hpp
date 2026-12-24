
// ================================================================================
// Telegram bot: t.me/imguisource_bot
// Telegram channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Telegram channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
namespace velocity::game {
	struct scope_frame {
		std::uint32_t pawn{ }, weapon{ };
		math::vector3 velocity{ };
		bool walking{ }, on_ground{ };
		float accuracy_penalty{ }, turning_inaccuracy{ }, max_speed{ }, inaccuracy_move{ }, jump_initial{ },
			jump_apex{ }, jump_impulse{ }, fov{ };
	};
	[[nodiscard]] std::optional<scope_frame> read_scope( const entity_view&, const local_player&, std::uintptr_t client,
														 float fov, std::optional<float> jump_impulse );
	[[nodiscard]] std::optional<scope_frame> read_scope_runtime( const entity_view&, const local_player&, float fov, std::optional<float> jump_impulse );
	[[nodiscard]] std::optional<float> scope_spread_pixels( const scope_frame&, float screen_height );
} // namespace velocity::game
