#pragma once
#include <core/systems/lua/lua_engine.hpp>
#include <external/xdraw/xdraw.hpp>
#include <external/xdraw/xui/xui.hpp>
#include <lua.hpp>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace velocity::lua::detail {

	inline constexpr const char* k_vec_mt = "velocity.vector";
	inline constexpr const char* k_col_mt = "velocity.color";
	inline constexpr const char* k_font_mt = "velocity.font";
	inline constexpr const char* k_img_mt = "velocity.image";
	inline constexpr const char* k_event_handle_mt = "velocity.event_handle";
	inline constexpr const char* k_ui_group_mt = "velocity.ui_group";
	inline constexpr const char* k_ui_item_mt = "velocity.ui_item";
	inline constexpr const char* k_cvar_mt = "velocity.cvar";
	inline constexpr const char* k_entity_mt = "velocity.entity";
	inline constexpr const char* k_esp_group_mt = "velocity.esp_group";
	inline constexpr const char* k_material_mt = "velocity.material";
	inline constexpr const char* k_trace_mt = "velocity.trace";

	struct lua_vec3 {
		double x{ 0.0 };
		double y{ 0.0 };
		double z{ 0.0 };
	};

	struct lua_color {
		int r{ 255 };
		int g{ 255 };
		int b{ 255 };
		int a{ 255 };

		[[nodiscard]] xdraw::color to_xdraw( ) const noexcept
		{
			auto clamp_u8 = []( int v ) -> std::uint8_t {
				return static_cast<std::uint8_t>( v < 0 ? 0 : ( v > 255 ? 255 : v ) );
			};
			return xdraw::color{ clamp_u8( r ), clamp_u8( g ), clamp_u8( b ), clamp_u8( a ) };
		}
	};

	struct lua_font_ud {
		xdraw::font* font{ nullptr };
		std::string source_path;
		float size{ 14.0f };
		std::string flags;
	};

	struct lua_img_ud {
		std::shared_ptr<xdraw::texture> tex;
		int width{ 0 };
		int height{ 0 };
	};

	enum class ui_item_kind {
		switch_box,
		slider,
		combo,
		selectable,
		color_picker,
		button,
		hotkey,
		input,
		list,
		label,
		texture
	};

	struct ui_group_state;

	struct ui_item_state : std::enable_shared_from_this<ui_item_state> {
		std::uint64_t id{ 0 };
		ui_item_kind kind{ ui_item_kind::label };
		std::string name;
		std::string tooltip;
		bool visible{ true };
		bool disabled{ false };

		// Values & defaults
		bool bool_val{ false };
		bool bool_default{ false };
		float float_val{ 0.0f };
		float float_default{ 0.0f };
		float min_val{ 0.0f };
		float max_val{ 100.0f };
		float scale{ 1.0f };
		std::string slider_suffix;
		int tooltip_fn_ref{ LUA_NOREF };

		int int_val{ 0 };
		int int_default{ 0 };
		std::vector<std::string> items;
		std::vector<const char*> labels;
		std::unique_ptr<bool[]> selections;
		void update_options( std::vector<std::string> options )
		{
			items = std::move( options );
			labels.clear( );
			labels.reserve( items.size( ) );
			for ( const auto& option : items ) labels.push_back( option.c_str( ) );
			if ( kind == ui_item_kind::selectable ) selections = std::make_unique<bool[]>( items.size( ) );
		}
		std::vector<bool> multi_val;
		std::vector<bool> multi_default;

		lua_color col_val{ 255, 255, 255, 255 };
		lua_color col_default{ 255, 255, 255, 255 };
		std::string str_val;
		std::string str_default;

		std::shared_ptr<xdraw::texture> img_tex;
		float img_w{ 0.0f };
		float img_h{ 0.0f };
		float img_rounding{ 0.0f };

		// Override value stored in Lua registry (LUA_NOREF = no override)
		int override_ref{ LUA_NOREF };

		// Callbacks stored as Lua registry refs
		std::vector<int> callback_refs;

		// Optional inline color picker or attached popup sub-group
		std::shared_ptr<ui_item_state> inline_color;
		std::shared_ptr<ui_group_state> sub_group;
		ui_group_state* parent_group{ nullptr };
		ui_item_state* parent_item{ nullptr };

		// xui::setting backing for checkbox
		std::optional<xui::setting> xui_bool_setting;
		~ui_item_state( )
		{
			if ( xui_bool_setting ) xui::binds::unregister_setting( &*xui_bool_setting );
		}
	};

	struct ui_group_state : std::enable_shared_from_this<ui_group_state> {
		std::string tab;
		std::string name;
		int column{ 0 };
		std::vector<std::shared_ptr<ui_item_state>> items;
	};

	struct scheduled_task {
		std::uint64_t id{};
		std::chrono::steady_clock::time_point due;
		int fn_ref{ LUA_NOREF };
		std::vector<int> arg_refs;
	};

	struct toast_notification {
		std::string title;
		std::string text;
		std::chrono::steady_clock::time_point created;
		float duration{ 4.0f };
	};

	struct render_rotation {
		float cosine{ 1.0f }, sine{ 0.0f };
		float cx{ 0.0f };
		float cy{ 0.0f };
	};

	enum class esp_target_group : int {
		enemy = 0,
		team = 1,
		self = 2
	};

	enum class esp_builder_kind : int {
		text = 0,
		bar = 1,
		item = 2
	};

	struct esp_builder_entry {
		esp_target_group target{ esp_target_group::enemy };
		esp_builder_kind kind{ esp_builder_kind::text };
		std::string name;
		std::string preview;
		bool enabled{ true };
		int fn_ref{ LUA_NOREF };
		std::shared_ptr<ui_group_state> sub_group;
	};

	struct pending_http_callback {
		std::uint64_t script_generation{ 0 };
		int fn_ref{ LUA_NOREF };
		std::string body;
		long status_code{ 0 };
		bool ok{ false };
		std::unordered_map<std::string, std::string> headers;
	};

	struct script_instance {
		std::string name;
		std::filesystem::path path;
		lua_State* L{ nullptr };
		std::uint64_t generation{ 0 };
		bool loaded{ false };
		bool pending_reload{ false };
		bool pending_unload{ false };
		std::string sidebar_name;
		std::string sidebar_icon;
		std::string last_error;

		// Event name -> list of registry function refs
		std::unordered_map<std::string, std::vector<int>> events;
		// UI groups created by this script
		std::vector<std::shared_ptr<ui_group_state>> ui_groups;
		// Custom ESP builders registered via esp.enemy / esp.team / esp.self
		std::vector<std::shared_ptr<esp_builder_entry>> esp_builders;
		// Scheduled execute_after timers
		std::uint64_t next_timer_id{ 1 };
		std::vector<scheduled_task> timers;
		std::vector<scheduled_task> due_tasks;
		std::chrono::steady_clock::time_point next_due{ std::chrono::steady_clock::time_point::max( ) };
		// Loaded fonts / textures owned for cleanup on reset_render_resources
		std::vector<std::weak_ptr<xdraw::texture>> owned_textures;
		// Database path
		std::filesystem::path db_path;
		// Per-frame render state
		int clip_depth{ 0 };
		std::vector<render_rotation> rotation_stack;
		std::vector<float> draw_points;

		void destroy( );
	};

	// Host runtime context shared across Lua module bindings
	struct host_context {
		bool in_render_callback{ false };
		float menu_x{ 100.0f };
		float menu_y{ 100.0f };
		float menu_w{ 860.0f };
		float menu_h{ 640.0f };
		float menu_alpha{ 0.0f };
		std::uint64_t next_item_id{ 1 };
		std::uint64_t frame_count{ 0 };
		std::chrono::steady_clock::time_point start_time{ std::chrono::steady_clock::now( ) };
		std::vector<toast_notification> notifications;
		std::vector<log_entry> logs;

		void push_log( std::string script, std::string text, bool is_error = false );
		void push_notify( std::string title, std::string text, float duration = 4.0f );
	};

	// Retrieve script_instance* / host_context* from lua_State registry
	inline constexpr const char* k_reg_script = "__velocity_script_ptr";
	inline constexpr const char* k_reg_host = "__velocity_host_ptr";

	[[nodiscard]] script_instance* get_script( lua_State* L );
	[[nodiscard]] host_context* get_host( lua_State* L );

	// Type helpers (lua_types.cpp)
	lua_vec3* push_vec3( lua_State* L, double x, double y, double z = 0.0 );
	lua_vec3* check_vec3( lua_State* L, int idx );
	lua_vec3* opt_vec3( lua_State* L, int idx );

	lua_color* push_color( lua_State* L, int r, int g, int b, int a = 255 );
	lua_color* check_color( lua_State* L, int idx );
	lua_color* opt_color( lua_State* L, int idx );

	bool parse_hex_color( std::string_view hex, lua_color& out );
	void register_types_and_math( lua_State* L );

	// Module registrations
	void register_render_module( lua_State* L );
	void register_ui_module( lua_State* L );
	void register_core_modules( lua_State* L );
	void register_game_modules( lua_State* L );
	void register_ffi_helpers( lua_State* L );

	// Runtime hooks called from engine::on_render()
	void render_script_esp_builders( script_instance& script );
	void dispatch_pending_http( script_instance& script );
	void push_ffi_void_ptr( lua_State* L, std::uintptr_t addr );
	std::uintptr_t lua_to_ptr( lua_State* L, int idx );

	// UI helpers
	void push_ui_item_value( lua_State* L, const ui_item_state& item );
	void invoke_ui_callbacks( lua_State* L, script_instance* script, ui_item_state& item );
	void draw_script_ui_groups( script_instance& script );
	int push_ui_group_ud( lua_State* L, std::shared_ptr<ui_group_state> grp );

	// Event helpers
	void fire_script_event( script_instance& script, const std::string& name, int nargs_on_stack = 0 );
	void fire_script_event_with_payload( script_instance& script, const game_event_payload& payload );

	// Safe world-to-screen hook (implemented in lua_render.cpp, overridable for standalone tests)
	std::optional<lua_vec3> project_world_to_screen( const lua_vec3& world );

	// Utility: protected call with error logging
	bool safe_pcall( lua_State* L, int nargs, int nresults, const char* context_label );

} // namespace velocity::lua::detail
