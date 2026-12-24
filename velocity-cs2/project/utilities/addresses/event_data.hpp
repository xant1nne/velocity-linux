
// ================================================================================
// t.me/imguisource_bot | t.me/ImGui_Source_FIXNEY (ImGui Source) | t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <cstdint>
#include <string_view>
namespace linux_event_data {
inline constexpr std::string_view client_build_id="2315addf9eb584bad7baaf02b7b56946d3e41967";
inline constexpr std::string_view engine_build_id="55c28d07ffa759d7d78237008661d15543c64753";
inline constexpr std::uintptr_t hud_storage_rva=0x49c0ce0;
inline constexpr std::uintptr_t hud_find_rva=0x1d22700;
inline constexpr std::uintptr_t voice_vtable_rva=0x4546708;
inline constexpr std::uintptr_t voice_hud_vtable_rva=0x45469f8;
inline constexpr std::uintptr_t chat_vtable_rva=0x45400e8;
inline constexpr std::uintptr_t chat_hud_vtable_rva=0x45403e8;
inline constexpr std::uintptr_t hud_base_offset=0x20;
inline constexpr std::uintptr_t voice_print_rva=0x1d6f580;
inline constexpr std::uintptr_t voice_pending_count_offset=0x128;
inline constexpr std::uintptr_t voice_pending_data_offset=0x130;
inline constexpr std::uintptr_t voice_record_stride=0x820;
inline constexpr std::uintptr_t voice_record_panel_offset=0x800;
inline constexpr std::uintptr_t hud_tree_offset=0x258;
inline constexpr std::uintptr_t hud_tree_root_offset=0x270;
inline constexpr std::uintptr_t hud_tree_data_offset=0x268;
inline constexpr std::uintptr_t hud_tree_capacity_offset=0x264;
inline constexpr std::uintptr_t hud_node_stride=0x20;
inline constexpr std::uintptr_t hud_node_name_offset=0x10;
inline constexpr std::uintptr_t hud_node_value_offset=0x18;
inline constexpr std::uintptr_t chat_history_data_offset=0x88;
inline constexpr std::uintptr_t chat_history_size_offset=0x90;
inline constexpr std::uintptr_t chat_history_limit=0x2800;
inline constexpr std::uintptr_t report_network_vtable_rva=0x43dfc18;
inline constexpr std::uintptr_t report_vtable_rva=0x4452448;
inline constexpr std::uintptr_t report_parse_slot=0xa;
inline constexpr std::uintptr_t report_parse_rva=0x11b0890;
inline constexpr std::uintptr_t report_fields_offset=0x10;
inline constexpr std::uintptr_t report_position_offset=0x18;
inline constexpr std::uintptr_t report_timestamp_offset=0x24;
inline constexpr std::uintptr_t manager_storage_rva=0x49217f0;
inline constexpr std::uintptr_t manager_vtable_rva=0x44e1670;
inline constexpr std::uintptr_t event_vtable_rva=0x44e1548;
inline constexpr std::uintptr_t add_listener_slot=0x4;
inline constexpr std::uintptr_t add_listener_rva=0x1725dd0;
inline constexpr std::uintptr_t remove_listener_slot=0x6;
inline constexpr std::uintptr_t remove_listener_rva=0x16deaa0;
inline constexpr std::uintptr_t engine_singleton_rva=0xaf65c0;
inline constexpr std::uintptr_t engine_vtable_rva=0xa74258;
inline constexpr std::uintptr_t server_command_slot=0x32;
inline constexpr std::uintptr_t server_command_rva=0x509790;
inline constexpr std::uintptr_t set_info_rva=0x5a4de0;
inline constexpr std::uintptr_t command_argc_offset=0x438;
inline constexpr std::uintptr_t command_argv_offset=0x440;
inline constexpr std::uintptr_t death_vtable_rva=0x4540e80;
inline constexpr std::uintptr_t death_hud_vtable_rva=0x4541168;
inline constexpr std::uintptr_t death_event_slot=0x2;
inline constexpr std::uintptr_t death_event_rva=0x1d24590;
inline constexpr std::uintptr_t death_clear_rva=0x1d0cc40;
inline constexpr std::uintptr_t death_lifetime_offset=0x70;
inline constexpr std::uintptr_t death_children_offset=0x58;
inline constexpr std::uintptr_t death_lifetime_symbol_rva=0x49c0448;
inline constexpr std::uintptr_t death_hidden_symbol_rva=0x49c0548;
inline constexpr std::uintptr_t get_bool_slot=0x7;
inline constexpr std::uintptr_t get_bool_rva=0x16c73d0;
inline constexpr std::uintptr_t get_int_slot=0x8;
inline constexpr std::uintptr_t get_int_rva=0x16c7400;
inline constexpr std::uintptr_t get_float_slot=0xa;
inline constexpr std::uintptr_t get_float_rva=0x16c7460;
inline constexpr std::uintptr_t get_string_slot=0xb;
inline constexpr std::uintptr_t get_string_rva=0x16c7490;
inline constexpr std::uintptr_t get_controller_slot=0x11;
inline constexpr std::uintptr_t get_controller_rva=0x16f2540;
} // namespace linux_event_data
