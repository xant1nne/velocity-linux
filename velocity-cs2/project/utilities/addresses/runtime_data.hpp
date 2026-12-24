
// ================================================================================
// Эксклюзив от @imguisource_bot
// Канал: @ImGui_Source_FIXNEY (ImGui Source)
// Резерв: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <cstdint>
#include <string_view>
#include <core/systems/schemas.hpp>
namespace linux_runtime_data {
inline constexpr std::string_view client_build_id = "a14cb5ccafed788555392ab057e10d798adc3c2c";
inline constexpr std::uintptr_t entity_storage_rva = 0x4b9a750;
inline constexpr std::uintptr_t entity_system_vtable_rva = 0x44e0330;
inline constexpr std::uintptr_t controller_vtable_rva = 0x44cd428;
inline constexpr std::uintptr_t pawn_vtable_rva = 0x45109b0;
inline constexpr std::uint32_t local_offset = systems::schemas::lookup( "CBasePlayerController", "m_bIsLocalPlayerController" );
inline constexpr std::uint32_t pawn_handle_offset = systems::schemas::lookup( "CCSPlayerController", "m_hPlayerPawn" );
inline constexpr std::uint32_t health_offset = systems::schemas::lookup( "C_BaseEntity", "m_iHealth" );
inline constexpr std::uint32_t life_state_offset = systems::schemas::lookup( "C_BaseEntity", "m_lifeState" );
inline constexpr std::uint32_t team_offset = systems::schemas::lookup( "C_BaseEntity", "m_iTeamNum" );
inline constexpr std::uint32_t velocity_offset = systems::schemas::lookup( "C_BaseEntity", "m_vecAbsVelocity" );
inline constexpr std::uint32_t scoped_offset = systems::schemas::lookup( "C_CSPlayerPawn", "m_bIsScoped" );
inline constexpr std::uint32_t spotted_offset = systems::schemas::lookup( "C_CSPlayerPawn", "m_entitySpottedState" ) + systems::schemas::lookup( "EntitySpottedState_t", "m_bSpotted" );
}
namespace linux_runtime_data {
inline constexpr std::string_view sdl_build_id = "bd510b1426473d896fb9558491c57018e4a6513d";
inline constexpr std::uintptr_t sdl_poll_export_rva = 0x76180;
inline constexpr std::uintptr_t sdl_poll_slot_rva = 0x2f8d88;
inline constexpr std::uintptr_t sdl_peep_export_rva = 0x76160;
inline constexpr std::uintptr_t sdl_peep_slot_rva = 0x2f8d78;
inline constexpr std::uintptr_t sdl_relative_export_rva = 0x76ed0;
inline constexpr std::uintptr_t sdl_relative_slot_rva = 0x2f9428;
}
