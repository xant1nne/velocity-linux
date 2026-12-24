
// ================================================================================
// Все обновления тут:
// Бот: https://t.me/imguisource_bot
// Канал: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй: https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <chrono>
#include <mutex>
#include <optional>
namespace features::combat::quickpeek_state {
 struct value { math::vector3 anchor{}; bool returning{}; std::chrono::steady_clock::time_point updated{}; };
 inline std::mutex guard; inline value state{};
 inline void publish(const math::vector3& anchor,bool returning) { std::lock_guard lock{guard}; state={anchor,returning,std::chrono::steady_clock::now()}; }
 inline void clear() { std::lock_guard lock{guard}; state={}; }
 inline std::optional<value> current() { std::lock_guard lock{guard}; if (std::chrono::steady_clock::now()-state.updated>std::chrono::milliseconds(250)) return {}; return state; }
}
