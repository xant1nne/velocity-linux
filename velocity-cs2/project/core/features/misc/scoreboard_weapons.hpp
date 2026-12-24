
// ================================================================================
// Source archive verified by @imguisource_bot
// Channels:
// - ImGui Source (t.me/ImGui_Source_FIXNEY)
// - shit src 🧨 (t.me/il2cpp_src)
// ================================================================================

#pragma once
#include <string_view>

namespace velocity::game {
	void set_scoreboard_weapons_enabled(bool enabled);
	void update_scoreboard_weapons();
	class panorama_scripts {
	public:
		static bool run_main_menu( std::string_view script );
		static void enqueue_main_menu( std::string_view script );
	};
}
