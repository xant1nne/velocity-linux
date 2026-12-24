
// ================================================================================
// --------------------------------------------------
// * Telegram Bot: @imguisource_bot
// * ImGui Source: t.me/ImGui_Source_FIXNEY
// * shit src 🧨: t.me/il2cpp_src
// --------------------------------------------------
// ================================================================================

#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
namespace features::combat {
 class fire_delay {
  using clock = std::chrono::steady_clock;
  std::uint32_t target_{};
  clock::time_point acquired_{};
  bool fired_{};
 public:
  void reset() { target_ = 0; acquired_ = {}; fired_ = false; }
  bool observe(std::uint32_t target, std::uintptr_t weapon, int milliseconds, clock::time_point now = clock::now()) {
   if (!target || !weapon) { reset(); return false; }
   if (target != target_) { target_ = target; acquired_ = now; fired_ = false; }
   return fired_ || now - acquired_ >= std::chrono::milliseconds(std::clamp(milliseconds, 0, 1000));
  }
  void fired() { if (target_) fired_ = true; }
 };
}
