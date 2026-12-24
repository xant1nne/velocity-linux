
// ================================================================================
// Bot: @imguisource_bot
// Channel #1: @ImGui_Source_FIXNEY | ImGui Source
// Channel #2: @il2cpp_src | shit src 🧨
// ================================================================================

#pragma once
#include <array>
#include <cstdint>
#include <string_view>
namespace linux_scene_data {
inline constexpr std::string_view client_build_id="2315addf9eb584bad7baaf02b7b56946d3e41967";
inline constexpr std::uintptr_t set_vector_rva=0xd3b520;
inline constexpr std::uintptr_t get_vector_rva=0x20e6370;
inline constexpr std::uintptr_t set_resource_rva=0x1b587f0;
inline constexpr std::uintptr_t vector_to_resource_offset=0x230;
inline constexpr std::array<std::uintptr_t, 2> resource_calls{ 0x2125ccc, 0x212645b };
}
