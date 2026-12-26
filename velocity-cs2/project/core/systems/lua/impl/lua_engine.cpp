#include <core/systems/lua/lua_internal.hpp>
#include "lua_extensions.hpp"
#include <utilities/debug_log.hpp>
#include <utilities/utf8_text.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>

namespace velocity::lua {

	namespace detail {

		void script_instance::destroy( )
		{
			if ( L )
			{
				fire_script_event( *this, "shutdown", 0 );
				lua_close( L );
				L = nullptr;
			}
			loaded = false;
			pending_reload = false;
			pending_unload = false;
			++generation;
			events.clear( );
			ui_groups.clear( );
			esp_builders.clear( );
			timers.clear( );
			due_tasks.clear( );
			next_due = std::chrono::steady_clock::time_point::max( );
			owned_textures.clear( );
			clip_depth = 0;
			rotation_stack.clear( );
		}

		void host_context::push_log( std::string script, std::string text, bool is_error )
		{
			constexpr std::size_t k_max_logs = 200;
			if ( logs.size( ) >= k_max_logs )
			{
				logs.erase( logs.begin( ), logs.begin( ) + static_cast<std::ptrdiff_t>( logs.size( ) - k_max_logs + 1 ) );
			}
			logs.push_back( { std::move( script ), std::move( text ), is_error } );
		}

		void host_context::push_notify( std::string title, std::string text, float duration )
		{
			constexpr std::size_t k_max_notifies = 8;
			if ( notifications.size( ) >= k_max_notifies )
			{
				notifications.erase( notifications.begin( ) );
			}
			notifications.push_back( { std::move( title ), std::move( text ), std::chrono::steady_clock::now( ), duration } );
		}

		script_instance* get_script( lua_State* L )
		{
			lua_getfield( L, LUA_REGISTRYINDEX, k_reg_script );
			auto* ptr = static_cast<script_instance*>( lua_touserdata( L, -1 ) );
			lua_pop( L, 1 );
			return ptr;
		}

		host_context* get_host( lua_State* L )
		{
			lua_getfield( L, LUA_REGISTRYINDEX, k_reg_host );
			auto* ptr = static_cast<host_context*>( lua_touserdata( L, -1 ) );
			lua_pop( L, 1 );
			return ptr;
		}

		bool safe_pcall( lua_State* L, int nargs, int nresults, const char* context_label )
		{
			if ( lua_pcall( L, nargs, nresults, 0 ) == 0 ) return true;
			const char* err = lua_tostring( L, -1 );
			const std::string msg = err ? err : "unknown lua error";
			lua_pop( L, 1 );
			auto* s = get_script( L );
			auto* h = get_host( L );
			const std::string sname = s ? s->name : "lua";
			if ( s ) s->last_error = msg;
			if ( h ) h->push_log( sname, std::string( "[" ) + ( context_label ? context_label : "error" ) + "] " + msg, true );
			velocity::debug::log( "[lua:%s] %s error: %s", sname.c_str( ), context_label ? context_label : "runtime", msg.c_str( ) );
			return false;
		}

	} // namespace detail

	struct engine::impl {
		bool initialized{ false };
		detail::host_context host{};
		std::vector<std::unique_ptr<detail::script_instance>> scripts;
		std::mutex event_queue_mutex;
		std::vector<game_event_payload> pending_events;
		std::string ui_search;
		std::string selected_script;
		std::string repl_input;
		std::unique_ptr<detail::script_instance> repl_script;
		std::uint64_t next_generation{ 1 };
		bool show_console{ true };

		std::filesystem::path scripts_dir( ) const
		{
			if ( const char* xdg = std::getenv( "XDG_CONFIG_HOME" ); xdg && *xdg )
				return std::filesystem::path( xdg ) / "velocity" / "scripts";
			if ( const char* home = std::getenv( "HOME" ); home && *home )
				return std::filesystem::path( home ) / ".config" / "velocity" / "scripts";
			return std::filesystem::path( "scripts" );
		}

		detail::script_instance* find_script( const std::string& name )
		{
			for ( auto& s : scripts )
				if ( s->name == name ) return s.get( );
			return nullptr;
		}

		bool init_state_api( lua_State* L, detail::script_instance& s )
		{
			luaL_openlibs( L );

			// Sandbox out dangerous OS/process primitives while keeping standard Lua + bit + ffi + string/table/math
			lua_pushnil( L ); lua_setglobal( L, "io" );
			lua_getglobal( L, "os" );
			if ( lua_istable( L, -1 ) )
			{
				lua_pushnil( L ); lua_setfield( L, -2, "execute" );
				lua_pushnil( L ); lua_setfield( L, -2, "remove" );
				lua_pushnil( L ); lua_setfield( L, -2, "rename" );
				lua_pushnil( L ); lua_setfield( L, -2, "exit" );
			}
			lua_pop( L, 1 );

			// Store script & host pointers in Lua registry
			lua_pushlightuserdata( L, &s );
			lua_setfield( L, LUA_REGISTRYINDEX, detail::k_reg_script );
			lua_pushlightuserdata( L, &host );
			lua_setfield( L, LUA_REGISTRYINDEX, detail::k_reg_host );

			// Add scripts directory to package.path so scripts can require() sibling modules
			lua_getglobal( L, "package" );
			if ( lua_istable( L, -1 ) )
			{
				const std::string dir = scripts_dir( ).string( );
				const std::string ppath = dir + "/?.lua;" + dir + "/?/init.lua";
				lua_pushstring( L, ppath.c_str( ) );
				lua_setfield( L, -2, "path" );
			}
			lua_pop( L, 1 );

			detail::register_types_and_math( L );
			detail::register_render_module( L );
			detail::register_ui_module( L );
			detail::register_core_modules( L );
			detail::register_game_modules( L );
			detail::register_ffi_helpers( L );
			if ( luaL_loadbuffer( L, detail::extensions, sizeof( detail::extensions ) - 1, "=velocity/extensions" ) != 0 )
			{
				const char* error = lua_tostring( L, -1 );
				s.last_error = error ? error : "failed to load Lua extensions";
				host.push_log( s.name, s.last_error, true );
				lua_pop( L, 1 );
				return false;
			}
			return detail::safe_pcall( L, 0, 0, "extensions" );
		}

		bool load_instance( detail::script_instance& s )
		{
			s.destroy( );
			s.generation = next_generation++;
			s.last_error.clear( );

			lua_State* L = luaL_newstate( );
			if ( !L )
			{
				s.last_error = "luaL_newstate failed";
				return false;
			}
			if ( !init_state_api( L, s ) )
			{
				lua_close( L );
				return false;
			}

			s.L = L;
			s.db_path = scripts_dir( ) / ".db" / ( s.name + ".json" );

			if ( luaL_loadfile( L, s.path.c_str( ) ) != 0 )
			{
				const char* err = lua_tostring( L, -1 );
				s.last_error = err ? err : "syntax error";
				host.push_log( s.name, "[load] " + s.last_error, true );
				velocity::debug::log( "[lua:%s] load error: %s", s.name.c_str( ), s.last_error.c_str( ) );
				lua_close( L );
				s.L = nullptr;
				return false;
			}

			if ( !detail::safe_pcall( L, 0, 0, "init" ) )
			{
				s.destroy( );
				return false;
			}

			s.loaded = true;
			host.push_log( s.name, "loaded", false );
			velocity::debug::log( "[lua:%s] loaded (%s)", s.name.c_str( ), s.path.c_str( ) );
			return true;
		}

		void draw_notifications( )
		{
			if ( host.notifications.empty( ) ) return;
			const auto now = std::chrono::steady_clock::now( );
			auto& dl = xdraw::get( xdraw::layer::top );
			const auto& s = xui::ctx( ).style;
			const auto [ sw, sh ] = xdraw::viewport_size( );
			( void )sh;

			float y = 18.0f;
			for ( auto it = host.notifications.begin( ); it != host.notifications.end( ); )
			{
				const float elapsed = std::chrono::duration<float>( now - it->created ).count( );
				if ( elapsed >= it->duration )
				{
					it = host.notifications.erase( it );
					continue;
				}
				float alpha = 1.0f;
				if ( elapsed < 0.2f ) alpha = elapsed / 0.2f;
				else if ( elapsed > it->duration - 0.35f ) alpha = std::max( 0.0f, ( it->duration - elapsed ) / 0.35f );

				const auto [ tw, th ] = xdraw::measure_text( it->title );
				const auto [ bw, bh ] = xdraw::measure_text( it->text );
				const float box_w = std::clamp( std::max( tw, bw ) + 26.0f, 160.0f, 380.0f );
				const float box_h = th + bh + 18.0f;
				const float x = static_cast<float>( sw ) - box_w - 16.0f;

				auto bg = s.window_bg;
				bg.a = static_cast<std::uint8_t>( 215.0f * alpha );
				auto border = s.accent;
				border.a = static_cast<std::uint8_t>( 160.0f * alpha );
				auto tc = s.accent;
				tc.a = static_cast<std::uint8_t>( 255.0f * alpha );
				auto bc = s.text;
				bc.a = static_cast<std::uint8_t>( 235.0f * alpha );

				dl.rect_filled( x, y, box_w, box_h, bg, xdraw::corner_radius{ 6.0f } );
				dl.rect_filled( x, y, 3.0f, box_h, tc, xdraw::corner_radius::left( 6.0f ) );
				dl.rect( x, y, box_w, box_h, border, xdraw::corner_radius{ 6.0f }, 1.0f );
				dl.text( x + 12.0f, y + 6.0f, it->title, tc );
				dl.text( x + 12.0f, y + 10.0f + th, it->text, bc );

				y += box_h + 8.0f;
				++it;
			}
		}
	};

	engine::engine( ) : m_impl( std::make_unique<impl>( ) ) {}
	engine::~engine( ) { shutdown( ); }

	void engine::initialize( )
	{
		if ( m_impl->initialized ) return;
		m_impl->initialized = true;
		std::error_code ec;
		std::filesystem::create_directories( m_impl->scripts_dir( ), ec );
		refresh_scripts( );
	}

	void engine::shutdown( )
	{
		if ( !m_impl ) return;
		unload_all( );
		if ( m_impl->repl_script )
		{
			m_impl->repl_script->destroy( );
			m_impl->repl_script.reset( );
		}
		m_impl->initialized = false;
	}

	void engine::reset_render_resources( )
	{
		for ( auto& s : m_impl->scripts )
		{
			for ( auto& weak : s->owned_textures )
			{
				if ( auto tex = weak.lock( ) ) tex->release( );
			}
			s->owned_textures.clear( );
		}
	}

	std::filesystem::path engine::scripts_directory( ) const
	{
		return m_impl->scripts_dir( );
	}

	void engine::refresh_scripts( )
	{
		const auto dir = m_impl->scripts_dir( );
		std::error_code ec;
		std::filesystem::create_directories( dir, ec );

		std::vector<std::filesystem::path> found;
		for ( std::filesystem::directory_iterator it( dir, std::filesystem::directory_options::skip_permission_denied, ec ), end;
			  !ec && it != end; it.increment( ec ) )
		{
			if ( !it->is_regular_file( ec ) || ec ) continue;
			if ( it->path( ).extension( ) != ".lua" ) continue;
			found.push_back( it->path( ) );
		}
		std::sort( found.begin( ), found.end( ) );

		// Remove unloaded entries whose files disappeared
		std::erase_if( m_impl->scripts, [&]( const auto& s ) {
			if ( s->loaded ) return false;
			return std::find( found.begin( ), found.end( ), s->path ) == found.end( );
		} );

		// Add newly discovered scripts
		for ( const auto& p : found )
		{
			const auto name = p.stem( ).string( );
			if ( !m_impl->find_script( name ) )
			{
				auto inst = std::make_unique<detail::script_instance>( );
				inst->name = name;
				inst->path = p;
				m_impl->scripts.push_back( std::move( inst ) );
			}
		}
		std::sort( m_impl->scripts.begin( ), m_impl->scripts.end( ),
				   []( const auto& a, const auto& b ) { return a->name < b->name; } );
	}

	bool engine::load_script( const std::string& name )
	{
		initialize( );
		auto* s = m_impl->find_script( name );
		if ( !s )
		{
			refresh_scripts( );
			s = m_impl->find_script( name );
		}
		if ( !s ) return false;
		return m_impl->load_instance( *s );
	}

	bool engine::unload_script( const std::string& name )
	{
		auto* s = m_impl->find_script( name );
		if ( !s || !s->loaded ) return false;
		s->destroy( );
		m_impl->host.push_log( name, "unloaded", false );
		return true;
	}

	bool engine::reload_script( const std::string& name )
	{
		auto* s = m_impl->find_script( name );
		if ( !s ) return false;
		return m_impl->load_instance( *s );
	}

	void engine::reload_all( )
	{
		refresh_scripts( );
		for ( auto& s : m_impl->scripts )
		{
			if ( s->loaded ) m_impl->load_instance( *s );
		}
	}

	void engine::unload_all( )
	{
		for ( auto& s : m_impl->scripts )
		{
			if ( s->loaded ) s->destroy( );
		}
	}

	bool engine::create_example_script( )
	{
		initialize( );
		const auto p = m_impl->scripts_dir( ) / "example_hud.lua";
		std::ofstream out( p, std::ios::trunc );
		if ( !out ) return false;
		out << R"LUA(-- Velocity LuaJIT API Example (Neverlose-compatible)
local grp = ui.create("HUD", "Example Watermark")
local enabled = grp:switch("Enable Watermark", true)
local accent = enabled:color_picker(color(173, 192, 255, 255))
local title = grp:input("Title", "velocity lua")
local offset_x = grp:slider("Offset X", 8, 300, 16, 1, "px")

grp:button("Test Notify", function()
    common.add_notify("Velocity Lua", "Button clicked at " .. common.get_date("%H:%M:%S"), 3.0)
end)

events.render:set(function()
    if not enabled:get() then return end
    local text = string.format("%s | %s", title:get(), common.get_date("%H:%M:%S"))
    local sz = render.measure_text(1, text)
    local pos = vector(offset_x:get(), 16)
    local box = pos + vector(sz.x + 18, sz.y + 10)
    render.blur(pos, box, 1.0, 0.85, 6)
    render.rect(pos, box, color(16, 16, 22, 185), 6)
    render.rect(pos, pos + vector(sz.x + 18, 2), accent:get(), 2)
    render.text(1, pos + vector(9, 5), color(235, 240, 255, 255), "d", text)
end)
)LUA";
		out.close( );
		refresh_scripts( );
		m_impl->selected_script = "example_hud";
		return true;
	}

	void engine::on_render( )
	{
		if ( !m_impl->initialized ) initialize( );
		++m_impl->host.frame_count;

		// Drain queued game events safely on the render thread
		std::vector<game_event_payload> batch;
		{
			std::lock_guard lock( m_impl->event_queue_mutex );
			batch.swap( m_impl->pending_events );
		}

		const auto now = std::chrono::steady_clock::now( );
		m_impl->host.in_render_callback = true;

		for ( auto& sp : m_impl->scripts )
		{
			if ( !sp->loaded || !sp->L ) continue;

			// Dispatch completed async network.get / network.post callbacks
			detail::dispatch_pending_http( *sp );

			// Fire queued game events
			for ( const auto& ev : batch )
			{
				detail::fire_script_event_with_payload( *sp, ev );
			}

			// Fire due utils.execute_after timers
			if ( now >= sp->next_due )
			{
				sp->next_due = std::chrono::steady_clock::time_point::max( );
				std::erase_if( sp->timers, [&]( detail::scheduled_task& task ) {
					if ( task.due <= now )
					{
						sp->due_tasks.push_back( std::move( task ) );
						return true;
					}
					sp->next_due = std::min( sp->next_due, task.due );
					return false;
				} );
				for ( auto& t : sp->due_tasks )
				{
					if ( t.fn_ref == LUA_NOREF ) continue;
					lua_State* L = sp->L;
					const auto count = static_cast<int>( t.arg_refs.size( ) );
					const bool ready = lua_checkstack( L, count + 1 );
					if ( ready ) lua_rawgeti( L, LUA_REGISTRYINDEX, t.fn_ref );
					luaL_unref( L, LUA_REGISTRYINDEX, t.fn_ref );
					t.fn_ref = LUA_NOREF;
					for ( const int ref : t.arg_refs )
					{
						if ( ready )
						{
							if ( ref == LUA_REFNIL ) lua_pushnil( L );
							else lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
						}
						luaL_unref( L, LUA_REGISTRYINDEX, ref );
					}
					if ( ready ) detail::safe_pcall( L, count, 0, "execute_after" );
					else sp->last_error = "timer stack full";
				}
				sp->due_tasks.clear( );
			}

			// Fire render callback
			while ( sp->clip_depth > 0 )
			{
				xdraw::get( xdraw::layer::middle ).pop_clip( );
				--sp->clip_depth;
			}
			sp->rotation_stack.clear( );
			detail::fire_script_event( *sp, "render", 0 );
			detail::render_script_esp_builders( *sp );

			// Guard against leaked clip rects
			while ( sp->clip_depth > 0 )
			{
				xdraw::get( xdraw::layer::middle ).pop_clip( );
				--sp->clip_depth;
			}
			sp->rotation_stack.clear( );
		}

		m_impl->host.in_render_callback = false;

		// Process deferred reload/unload requests from scripts
		for ( auto& sp : m_impl->scripts )
		{
			if ( sp->pending_unload )
			{
				sp->destroy( );
				m_impl->host.push_log( sp->name, "unloaded by script", false );
			}
			else if ( sp->pending_reload )
			{
				m_impl->load_instance( *sp );
			}
		}

		m_impl->draw_notifications( );
	}

	void engine::on_config_state( std::string_view state )
	{
		for ( auto& sp : m_impl->scripts )
		{
			if ( !sp->loaded || !sp->L ) continue;
			lua_pushlstring( sp->L, state.data( ), state.size( ) );
			detail::fire_script_event( *sp, "config_state", 1 );
		}
	}

	void engine::enqueue_game_event( game_event_payload payload )
	{
		std::lock_guard lock( m_impl->event_queue_mutex );
		if ( m_impl->pending_events.size( ) < 128 )
		{
			m_impl->pending_events.push_back( std::move( payload ) );
		}
	}

	void engine::update_menu_state( float x, float y, float w, float h, float alpha )
	{
		m_impl->host.menu_x = x;
		m_impl->host.menu_y = y;
		m_impl->host.menu_w = w;
		m_impl->host.menu_h = h;
		m_impl->host.menu_alpha = alpha;
	}

	void engine::draw_menu_scripts( float body_x, float body_y, float body_w, float body_h, float win_x, float win_y )
	{
		if ( !m_impl->initialized ) initialize( );

		auto& dl = xui::draw::current( );
		const auto& s = xui::ctx( ).style;
		const auto& input = xui::ctx( ).input;
		const float left_w = std::floor( ( body_w - tokens::gap ) * 0.44f );
		const float right_w = body_w - tokens::gap - left_w;

		// Left column: Script list + controls + console output
		xui::layout::set_cursor( body_x - win_x, body_y - win_y );
		if ( xui::begin_child( "##lua_manager", left_w, body_h, false ) )
		{
			const float avail_w = xui::layout::avail( ).first;
			xui::text_input( "##lua_search", m_impl->ui_search, 64, "search scripts..." );

			const float btn_gap = 6.0f;
			const float btn_w = std::floor( ( avail_w - btn_gap * 2.0f ) / 3.0f );
			if ( xui::button( "refresh##lua", btn_w, 24.0f ) ) refresh_scripts( );
			xui::layout::same_line( btn_gap );
			if ( xui::button( "reload all##lua", btn_w, 24.0f ) ) reload_all( );
			xui::layout::same_line( btn_gap );
			if ( xui::button( "example##lua", avail_w - btn_w * 2.0f - btn_gap * 2.0f, 24.0f ) )
			{
				( void )create_example_script( );
			}
			xui::layout::new_line( );

			const float rem_h = std::max( 120.0f, xui::layout::avail( ).second );
			const float list_h = std::floor( rem_h * 0.52f );
			const float console_h = std::max( 60.0f, rem_h - list_h - 36.0f );

			if ( xui::begin_child( "##lua_list", avail_w, list_h, true ) )
			{
				const float row_w = xui::layout::avail( ).first;
				const auto filter = utf8_text::lower( m_impl->ui_search );
				int shown = 0;

				for ( auto& sp : m_impl->scripts )
				{
					if ( !filter.empty( ) && utf8_text::lower( sp->name ).find( filter ) == std::string::npos ) continue;
					++shown;

					const auto row = xui::layout::item( row_w, 26.0f );
					const bool selected = ( m_impl->selected_script == sp->name );
					const bool hovered = !xui::ctx( ).overlay_blocking( ) && input.in_rect( row );

					if ( hovered && input.mouse_clicked )
					{
						m_impl->selected_script = sp->name;
					}
					if ( hovered && input.mouse_double_clicked )
					{
						if ( sp->loaded ) unload_script( sp->name );
						else load_script( sp->name );
					}

					const auto bg = selected ? s.accent.alpha( 55 )
											 : ( hovered ? s.button_hovered.alpha( 130 ) : xdraw::color{ 0, 0, 0, 0 } );
					if ( bg.a > 0 )
						dl.rect_filled( row.x, row.y, row.w, row.h, bg, xdraw::corner_radius{ s.tui_mode ? 0.0f : 4.0f } );

					const auto dot_col = sp->loaded ? xdraw::color{ 110, 235, 145, 255 }
													: ( !sp->last_error.empty( ) ? xdraw::color{ 240, 100, 100, 255 }
																				 : s.text_dim );
					dl.circle_filled( row.x + 10.0f, row.center_y( ), 3.5f, dot_col, 10 );

					const auto lbl = xui::truncate( sp->name + ".lua", row.w - 68.0f );
					const auto [ lw, lh ] = xdraw::measure_text( lbl );
					( void )lw;
					dl.text( row.x + 20.0f, std::floor( row.center_y( ) - lh * 0.5f ), lbl,
							 selected || sp->loaded ? s.text : s.text_dim );

					const char* state_str = sp->loaded ? "active" : "idle";
					const auto [ sw_t, sh_t ] = xdraw::measure_text( state_str );
					dl.text( row.right( ) - sw_t - 8.0f, std::floor( row.center_y( ) - sh_t * 0.5f ), state_str,
							 sp->loaded ? s.accent : s.text_dim );
				}

				if ( shown == 0 )
				{
					xui::text( "no scripts in ~/.config/velocity/scripts", s.text_dim );
				}
				xui::end_child( );
			}

			// Action bar for selected script
			auto* sel = m_impl->find_script( m_impl->selected_script );
			const float half_btn = std::floor( ( avail_w - btn_gap ) * 0.5f );
			if ( sel )
			{
				if ( xui::button( sel->loaded ? "unload##lua_sel" : "load##lua_sel", half_btn, 24.0f ) )
				{
					if ( sel->loaded ) unload_script( sel->name );
					else load_script( sel->name );
				}
				xui::layout::same_line( btn_gap );
				if ( xui::button( "reload##lua_sel", avail_w - half_btn - btn_gap, 24.0f ) )
				{
					reload_script( sel->name );
				}
				xui::layout::new_line( );
			}
			else
			{
				if ( xui::button( "clear console##lua", avail_w, 24.0f ) ) clear_logs( );
			}

			// Console output box
			if ( xui::begin_child( "##lua_console", avail_w, console_h, true ) )
			{
				const float cw = xui::layout::avail( ).first;
				if ( m_impl->host.logs.empty( ) )
				{
					xui::text( "lua console ready", s.text_dim );
				}
				else
				{
					for ( const auto& entry : m_impl->host.logs )
					{
						const std::string line = entry.script.empty( ) ? entry.text : ( "[" + entry.script + "] " + entry.text );
						const auto col = entry.is_error ? xdraw::color{ 245, 110, 110, 255 } : s.text_dim;
						xui::text( xui::truncate( line, cw - 6.0f ), col );
					}
				}
				xui::end_child( );
			}

			xui::end_child( );
		}

		// Right column: Script UI elements created via ui.create(...)
		xui::layout::set_cursor( body_x - win_x + left_w + tokens::gap, body_y - win_y );
		if ( xui::begin_child( "##lua_script_ui", right_w, body_h, true ) )
		{
			auto* sel = m_impl->find_script( m_impl->selected_script );
			if ( sel && sel->loaded && !sel->ui_groups.empty( ) )
			{
				detail::draw_script_ui_groups( *sel );
			}
			else
			{
				bool any_drawn = false;
				for ( auto& sp : m_impl->scripts )
				{
					if ( sp->loaded && !sp->ui_groups.empty( ) )
					{
						detail::draw_script_ui_groups( *sp );
						any_drawn = true;
					}
				}
				if ( !any_drawn )
				{
					xui::text( "select and load a script to view its UI controls", s.text_dim );
					xui::layout::spacing( 4.0f );
					xui::text( "scripts folder: ~/.config/velocity/scripts/", s.text_dim );
				}
			}
			xui::end_child( );
		}
	}

	bool engine::eval_console_snippet( const std::string& code )
	{
		if ( code.empty( ) ) return false;
		initialize( );
		if ( !m_impl->repl_script )
		{
			m_impl->repl_script = std::make_unique<detail::script_instance>( );
			m_impl->repl_script->name = "console";
			m_impl->repl_script->generation = m_impl->next_generation++;
			m_impl->repl_script->db_path = m_impl->scripts_dir( ) / ".db" / "console.json";
			lua_State* L = luaL_newstate( );
			if ( !L || !m_impl->init_state_api( L, *m_impl->repl_script ) )
			{
				if ( L ) lua_close( L );
				m_impl->repl_script.reset( );
				return false;
			}
			m_impl->repl_script->L = L;
			m_impl->repl_script->loaded = true;
		}
		lua_State* L = m_impl->repl_script->L;
		m_impl->host.push_log( ">", code, false );

		// Try expression form first (`return <code>`) so typing `entity.get_local_player()` prints its value
		const std::string expr = "return " + code;
		const int base_top = lua_gettop( L );
		bool loaded_ok = ( luaL_loadbuffer( L, expr.data( ), expr.size( ), "=console" ) == 0 );
		if ( !loaded_ok )
		{
			lua_pop( L, 1 );
			loaded_ok = ( luaL_loadbuffer( L, code.data( ), code.size( ), "=console" ) == 0 );
		}
		if ( !loaded_ok )
		{
			const char* err = lua_tostring( L, -1 );
			m_impl->host.push_log( "console", err ? err : "syntax error", true );
			lua_pop( L, 1 );
			return false;
		}
		if ( !detail::safe_pcall( L, 0, LUA_MULTRET, "console" ) )
		{
			lua_settop( L, base_top );
			return false;
		}
		const int nret = lua_gettop( L ) - base_top;
		if ( nret > 0 )
		{
			std::string out;
			for ( int i = 1; i <= nret; ++i )
			{
				if ( i > 1 ) out += "\t";
				lua_getglobal( L, "tostring" );
				lua_pushvalue( L, base_top + i );
				if ( lua_pcall( L, 1, 1, 0 ) == 0 && lua_isstring( L, -1 ) )
					out += lua_tostring( L, -1 );
				else
					out += "<value>";
				lua_pop( L, 1 );
			}
			m_impl->host.push_log( "=", out, false );
			lua_settop( L, base_top );
		}
		return true;
	}

	void engine::draw_menu_console( float body_x, float body_y, float body_w, float body_h, float win_x, float win_y )
	{
		if ( !m_impl->initialized ) initialize( );
		const auto& s = xui::ctx( ).style;
		const auto& input = xui::ctx( ).input;

		xui::layout::set_cursor( body_x - win_x, body_y - win_y );
		if ( !xui::begin_child( "##lua_console_full", body_w, body_h, false ) ) return;

		const float avail_w = xui::layout::avail( ).first;
		const float btn_gap = 6.0f;
		const float top_btn_w = 96.0f;
		if ( xui::button( "clear##luacon", top_btn_w, 24.0f ) ) clear_logs( );
		xui::layout::same_line( btn_gap );
		if ( xui::button( "reload all##luacon", top_btn_w, 24.0f ) ) reload_all( );
		xui::layout::same_line( btn_gap );
		if ( xui::button( "unload all##luacon", top_btn_w, 24.0f ) ) unload_all( );
		xui::layout::same_line( btn_gap );
		if ( xui::button( "reset repl##luacon", top_btn_w, 24.0f ) && m_impl->repl_script )
		{
			m_impl->repl_script->destroy( );
			m_impl->repl_script.reset( );
			m_impl->host.push_log( "console", "REPL state reset", false );
		}
		xui::layout::new_line( );

		const float log_h = std::max( 120.0f, xui::layout::avail( ).second - 36.0f );
		if ( xui::begin_child( "##lua_console_scroll", avail_w, log_h, true ) )
		{
			const float cw = xui::layout::avail( ).first;
			if ( m_impl->host.logs.empty( ) )
			{
				xui::text( "LuaJIT 2.1 + FFI console ready. Try: print(ffi.os, ffi.arch) or utils.get_netvar_offset('C_BaseEntity', 'm_iHealth')", s.text_dim );
			}
			else
			{
				for ( const auto& entry : m_impl->host.logs )
				{
					const std::string line = entry.script.empty( ) ? entry.text : ( "[" + entry.script + "] " + entry.text );
					const auto col = entry.is_error ? xdraw::color{ 245, 110, 110, 255 }
													: ( entry.script == ">" ? s.accent
																			: ( entry.script == "=" ? s.text : s.text_dim ) );
					xui::text( xui::truncate( line, cw - 6.0f ), col );
				}
			}
			xui::end_child( );
		}

		// Interactive REPL bar at bottom
		const float run_w = 78.0f;
		const float inp_w = std::max( 80.0f, avail_w - run_w - btn_gap );
		const bool was_active = ( xui::ctx( ).active_text_input != xui::null_id );
		if ( xui::begin_child( "##lua_repl_wrap", inp_w, 28.0f, false ) )
		{
			xui::text_input( "##lua_repl_in", m_impl->repl_input, 512, "lua expression / snippet (ffi, entity, utils, render...)" );
			xui::end_child( );
		}
		xui::layout::same_line( btn_gap );
		const auto presses = input.key_presses( );
		const bool pressed_enter = was_active && !m_impl->repl_input.empty( ) &&
								   std::find( presses.begin( ), presses.end( ), 0x0D ) != presses.end( );
		if ( ( xui::button( "run##lua_repl", run_w, 24.0f ) || pressed_enter ) && !m_impl->repl_input.empty( ) )
		{
			const std::string code = m_impl->repl_input;
			m_impl->repl_input.clear( );
			eval_console_snippet( code );
		}

		xui::end_child( );
	}

	std::vector<script_info> engine::list_scripts( ) const
	{
		std::vector<script_info> out;
		out.reserve( m_impl->scripts.size( ) );
		for ( const auto& s : m_impl->scripts )
		{
			out.push_back( { s->name, s->path, s->loaded, s->last_error } );
		}
		return out;
	}

	std::vector<log_entry> engine::recent_logs( ) const
	{
		return m_impl->host.logs;
	}

	void engine::clear_logs( )
	{
		m_impl->host.logs.clear( );
	}

} // namespace velocity::lua
