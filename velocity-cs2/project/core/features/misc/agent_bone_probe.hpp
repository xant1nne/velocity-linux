
// ================================================================================
// Source code from @imguisource_bot
// Primary: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Secondary: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#ifdef VELOCITY_DEVELOPMENT
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace velocity::game {
	struct agent_bone_indices { std::uint32_t count{}, hand{}, weapon{}; };
	[[nodiscard]] std::optional<agent_bone_indices> resolve_agent_bone_indices( const std::vector<std::string>& names );
	// Asset parsing runs on the existing worker pool, never in the render hook.
	[[nodiscard]] std::optional<agent_bone_indices> probe_agent_bones( const std::string& path );
}
#endif
