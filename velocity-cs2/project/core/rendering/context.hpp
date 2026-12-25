#pragma once
#include <string_view>
namespace velocity {
	void ensure_menu_graphics( );
	void draw_menu( );
	void shutdown_menu( );
	void set_menu_open( bool open );
	void initialize_menu_visibility( bool open );
	bool select_menu_page( std::string_view name, int subtab = 0 );
	bool menu_open( );
	bool menu_draw_active( );
} // namespace velocity
