
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#pragma once

#include <core/systems/commands.hpp>
#include <core/systems/entities.hpp>

namespace features::combat {
	struct recoil_state {
		math::vector3 previous{};
		bool tracking{};

		math::vector3 update( const math::vector3& punch, const bool shooting, const bool enabled )
		{
			const math::vector3 correction = shooting && enabled ? ( this->tracking ? this->previous : math::vector3{} ) - punch : math::vector3{};
			this->previous = punch;
			this->tracking = shooting && enabled;

			return correction;
		}
	};

	struct legit_plan {
		std::optional<math::vector3> camera;
		bool attack{};
		bool cock_revolver{}, secondary{};
		std::optional<math::vector3> shot_angles;
	};
	struct legit_shot_view {
		math::vector3 angles;
		int tick{};
		float fraction{};
	};

	[[nodiscard]] math::vector3 legit_recoil_camera( std::uint64_t owner );
	void publish_legit_settings();
	[[nodiscard]] bool legit_enabled();
	[[nodiscard]] legit_plan plan_legit_command( velocity::game::native_command& command, const velocity::game::local_player& local, const velocity::game::entity_view& entities, const velocity::game::entity_record& pawn, const velocity::game::entity_record& controller, const math::vector3& view, const std::optional<legit_shot_view>& shot_view, std::uint64_t physical_buttons );
}
