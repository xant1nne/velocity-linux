
// ================================================================================
// Скачано через бота @imguisource_bot
// Каналы проекта:
// -> ImGui Source: t.me/ImGui_Source_FIXNEY
// -> shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once

#ifdef VELOCITY_DEVELOPMENT
#include <array>
#include <atomic>

namespace velocity::frame_diagnostics {
	enum counter : unsigned { command, local_missing, owner_missing, frame_missing, replay,
		eligible, pose_applied, committed, action_blocked, count };
	inline std::array<std::atomic<unsigned>, count> counters{};
	inline void note( counter value ) noexcept { counters[value].fetch_add( 1, std::memory_order_relaxed ); }
	inline unsigned take( counter value ) noexcept { return counters[value].exchange( 0, std::memory_order_relaxed ); }
}
#endif
