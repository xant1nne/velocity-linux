
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>

namespace features::combat::antiaim_state {
	inline std::atomic<float> yaw{};
	inline std::atomic<std::int64_t> updated{};
	inline void publish(float value) {
		if (!std::isfinite(value)) return;
		yaw.store(value,std::memory_order_relaxed);
		updated.store(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(),std::memory_order_release);
	}
	inline std::optional<float> current() {
		const auto at=updated.load(std::memory_order_acquire);
		const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		if (at<=0 || now<at || now-at>250000000) return {};
		return yaw.load(std::memory_order_relaxed);
	}
}
