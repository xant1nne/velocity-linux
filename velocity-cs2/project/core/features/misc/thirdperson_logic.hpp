
// ================================================================================
// Exclusive release:
// TG Bot: t.me/imguisource_bot
// TG 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// TG 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <optional>
namespace features::misc::thirdperson_logic {
 class transient_plan_guard {
  using clock = std::chrono::steady_clock;
  std::uint32_t pawn_{0xffffffffu};
  clock::time_point last_valid_{};
  bool valid_{};
 public:
  void reset() { pawn_=0xffffffffu; last_valid_={}; valid_=false; }
  void record(std::uint32_t pawn,clock::time_point now) { pawn_=pawn; last_valid_=now; valid_=true; }
  bool hold_once(bool requested,std::uint32_t pawn,clock::time_point now) {
   if (!requested || !valid_ || (pawn!=pawn_ && pawn!=0xffffffffu) || now<last_valid_ || now-last_valid_>std::chrono::milliseconds(100)) { reset(); return false; }
   return true;
  }
 };
 struct resolved { math::vector3 position{}; float distance{}, fraction{}; bool firstperson{}; };
 inline bool needs_position_override(bool hit,bool firstperson,float native_distance,float planned_distance) {
  return !firstperson && std::isfinite(native_distance) && std::isfinite(planned_distance) &&
   (native_distance + 8.f < planned_distance || (hit && native_distance > planned_distance + 8.f));
 }
 inline std::optional<resolved> resolve(const math::vector3& eye,const math::vector3& desired,float requested,float fraction,bool hit,bool all_solid) {
  for (const auto n : {eye.x,eye.y,eye.z,desired.x,desired.y,desired.z,requested,fraction}) if (!std::isfinite(n)) return {};
  if (requested<0.f || fraction<0.f || fraction>1.f) return {};
  fraction=hit ? fraction : 1.f;
  const auto distance=requested*fraction; const bool firstperson=all_solid || distance<12.f;
  return resolved{firstperson ? eye : eye+(desired-eye)*fraction,distance,fraction,firstperson};
 }
}
