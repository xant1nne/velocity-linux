
// ================================================================================
// >> TG BOT: @imguisource_bot
// >> CHANNEL: @ImGui_Source_FIXNEY (ImGui Source)
// >> BACKUP: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <atomic>
#include <chrono>
#include <memory>
#include <string>

namespace features::changer {
	class lobby_changer {
		std::atomic<std::shared_ptr<const std::string>> published{};
		std::chrono::steady_clock::time_point next_publish{}, next_update{};
		bool applied{};

	public:
		void publish( const std::string& ct_model, const std::string& t_model );
		void update( );
	};
	inline lobby_changer g_lobby{};
}
