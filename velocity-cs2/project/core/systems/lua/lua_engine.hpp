#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace xdraw {
	struct draw_list;
}

namespace velocity::lua {

	struct script_info {
		std::string name;
		std::filesystem::path path;
		bool loaded{ false };
		std::string last_error;
	};

	struct log_entry {
		std::string script;
		std::string text;
		bool is_error{ false };
	};

	struct game_event_payload {
		std::string name;
		std::vector<std::pair<std::string, std::string>> strings;
		std::vector<std::pair<std::string, double>> numbers;
		std::vector<std::pair<std::string, bool>> bools;
	};

	class engine {
	public:
		engine( );
		~engine( );

		engine( const engine& ) = delete;
		engine& operator=( const engine& ) = delete;

		void initialize( );
		void shutdown( );
		void reset_render_resources( );

		[[nodiscard]] std::filesystem::path scripts_directory( ) const;
		void refresh_scripts( );

		bool load_script( const std::string& name );
		bool unload_script( const std::string& name );
		bool reload_script( const std::string& name );
		void reload_all( );
		void unload_all( );
		bool create_example_script( );

		void on_render( );
		void on_config_state( std::string_view state );
		void enqueue_game_event( game_event_payload payload );

		void update_menu_state( float x, float y, float w, float h, float alpha );
		void draw_menu_scripts( float body_x, float body_y, float body_w, float body_h, float win_x, float win_y );
		void draw_menu_console( float body_x, float body_y, float body_w, float body_h, float win_x, float win_y );
		bool eval_console_snippet( const std::string& code );

		[[nodiscard]] std::vector<script_info> list_scripts( ) const;
		[[nodiscard]] std::vector<log_entry> recent_logs( ) const;
		void clear_logs( );

	private:
		struct impl;
		std::unique_ptr<impl> m_impl;
	};

	inline engine g_engine;

} // namespace velocity::lua
