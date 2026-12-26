#include <core/systems/lua/lua_internal.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/features/misc/scoreboard_weapons.hpp>
#include <core/settings.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/events.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/sound.hpp>
#include <external/nlohmann/json.hpp>
#include <SDL3/SDL.h>
#include <utilities/debug_log.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

namespace velocity::lua::detail {

	namespace {
		// --- JSON conversion helpers (nlohmann::json <-> Lua) ---
		void push_json_value( lua_State* L, const nlohmann::json& j )
		{
			if ( j.is_null( ) )
			{
				lua_pushnil( L );
			}
			else if ( j.is_boolean( ) )
			{
				lua_pushboolean( L, j.get<bool>( ) ? 1 : 0 );
			}
			else if ( j.is_number_integer( ) )
			{
				lua_pushnumber( L, static_cast<double>( j.get<std::int64_t>( ) ) );
			}
			else if ( j.is_number_unsigned( ) )
			{
				lua_pushnumber( L, static_cast<double>( j.get<std::uint64_t>( ) ) );
			}
			else if ( j.is_number_float( ) )
			{
				lua_pushnumber( L, j.get<double>( ) );
			}
			else if ( j.is_string( ) )
			{
				const auto& s = j.get_ref<const std::string&>( );
				lua_pushlstring( L, s.data( ), s.size( ) );
			}
			else if ( j.is_array( ) )
			{
				lua_createtable( L, static_cast<int>( j.size( ) ), 0 );
				for ( std::size_t i = 0; i < j.size( ); ++i )
				{
					push_json_value( L, j[ i ] );
					lua_rawseti( L, -2, static_cast<int>( i ) + 1 );
				}
			}
			else if ( j.is_object( ) )
			{
				lua_createtable( L, 0, static_cast<int>( j.size( ) ) );
				for ( auto it = j.begin( ); it != j.end( ); ++it )
				{
					push_json_value( L, it.value( ) );
					lua_setfield( L, -2, it.key( ).c_str( ) );
				}
			}
			else
			{
				lua_pushnil( L );
			}
		}

		nlohmann::json lua_to_json( lua_State* L, int idx, int depth = 0 )
		{
			if ( depth > 32 ) return nullptr;
			if ( idx < 0 ) idx = lua_gettop( L ) + idx + 1;
			switch ( lua_type( L, idx ) )
			{
			case LUA_TNIL:
			case LUA_TNONE:
				return nullptr;
			case LUA_TBOOLEAN:
				return lua_toboolean( L, idx ) != 0;
			case LUA_TNUMBER:
				return lua_tonumber( L, idx );
			case LUA_TSTRING:
			{
				std::size_t len = 0;
				const char* s = lua_tolstring( L, idx, &len );
				return std::string( s, len );
			}
			case LUA_TTABLE:
			{
				bool is_array = true;
				std::size_t max_idx = 0;
				std::size_t count = 0;
				lua_pushnil( L );
				while ( lua_next( L, idx ) != 0 )
				{
					++count;
					if ( lua_type( L, -2 ) == LUA_TNUMBER )
					{
						const double k = lua_tonumber( L, -2 );
						if ( k >= 1.0 && std::floor( k ) == k )
							max_idx = std::max( max_idx, static_cast<std::size_t>( k ) );
						else
							is_array = false;
					}
					else
					{
						is_array = false;
					}
					lua_pop( L, 1 );
				}
				if ( count == 0 ) return nlohmann::json::object( );
				if ( is_array && max_idx == count )
				{
					nlohmann::json arr = nlohmann::json::array( );
					for ( std::size_t i = 1; i <= count; ++i )
					{
						lua_rawgeti( L, idx, static_cast<int>( i ) );
						arr.push_back( lua_to_json( L, -1, depth + 1 ) );
						lua_pop( L, 1 );
					}
					return arr;
				}
				nlohmann::json obj = nlohmann::json::object( );
				lua_pushnil( L );
				while ( lua_next( L, idx ) != 0 )
				{
					std::string key;
					if ( lua_type( L, -2 ) == LUA_TSTRING )
					{
						std::size_t klen = 0;
						const char* ks = lua_tolstring( L, -2, &klen );
						key.assign( ks, klen );
					}
					else if ( lua_type( L, -2 ) == LUA_TNUMBER )
					{
						key = std::to_string( static_cast<long long>( lua_tonumber( L, -2 ) ) );
					}
					if ( !key.empty( ) ) obj[ key ] = lua_to_json( L, -1, depth + 1 );
					lua_pop( L, 1 );
				}
				return obj;
			}
			default:
				return nullptr;
			}
		}

		// --- CRC32 ---
		std::uint32_t compute_crc32( const std::uint8_t* data, std::size_t len )
		{
			std::uint32_t crc = 0xFFFFFFFFu;
			for ( std::size_t i = 0; i < len; ++i )
			{
				crc ^= data[ i ];
				for ( int b = 0; b < 8; ++b )
				{
					const std::uint32_t mask = -( crc & 1u );
					crc = ( crc >> 1 ) ^ ( 0xEDB88320u & mask );
				}
			}
			return ~crc;
		}

		// --- EventHandle userdata ---
		struct event_handle_ud {
			std::string name;
		};

		int ev_gc( lua_State* L )
		{
			auto* ud = static_cast<event_handle_ud*>( luaL_checkudata( L, 1, k_event_handle_mt ) );
			ud->~event_handle_ud( );
			return 0;
		}

		bool event_has_fn( lua_State* L, const std::vector<int>& refs, int fn_idx )
		{
			for ( int ref : refs )
			{
				lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
				const bool same = lua_rawequal( L, -1, fn_idx ) != 0;
				lua_pop( L, 1 );
				if ( same ) return true;
			}
			return false;
		}

		void event_add_fn( lua_State* L, script_instance& s, const std::string& name, int fn_idx )
		{
			auto& vec = s.events[ name ];
			if ( event_has_fn( L, vec, fn_idx ) ) return;
			lua_pushvalue( L, fn_idx );
			vec.push_back( luaL_ref( L, LUA_REGISTRYINDEX ) );
		}

		void event_remove_fn( lua_State* L, script_instance& s, const std::string& name, int fn_idx )
		{
			auto it = s.events.find( name );
			if ( it == s.events.end( ) ) return;
			auto& vec = it->second;
			for ( auto vit = vec.begin( ); vit != vec.end( ); )
			{
				lua_rawgeti( L, LUA_REGISTRYINDEX, *vit );
				const bool same = lua_rawequal( L, -1, fn_idx ) != 0;
				lua_pop( L, 1 );
				if ( same )
				{
					luaL_unref( L, LUA_REGISTRYINDEX, *vit );
					vit = vec.erase( vit );
				}
				else
				{
					++vit;
				}
			}
		}

		int ev_inspect( lua_State* L )
		{
			auto* ud = static_cast<event_handle_ud*>( luaL_checkudata( L, 1, k_event_handle_mt ) );
			const int op = lua_tointeger( L, lua_upvalueindex( 1 ) );
			if ( op == 1 ) luaL_checktype( L, 2, LUA_TFUNCTION );
			auto* script = get_script( L );
			if ( !script ) return 0;
			const auto it = script->events.find( ud->name );
			const bool found = it != script->events.end( );
			if ( op == 1 ) lua_pushboolean( L, found && event_has_fn( L, it->second, 2 ) );
			else
			{
				lua_pushinteger( L, found ? it->second.size( ) : 0 );
				if ( op == 2 && found )
				{
					for ( const int ref : it->second ) luaL_unref( L, LUA_REGISTRYINDEX, ref );
					script->events.erase( it );
				}
			}
			return 1;
		}

		int ev_set( lua_State* L )
		{
			auto* ud = static_cast<event_handle_ud*>( luaL_checkudata( L, 1, k_event_handle_mt ) );
			luaL_checktype( L, 2, LUA_TFUNCTION );
			if ( auto* s = get_script( L ) ) event_add_fn( L, *s, ud->name, 2 );
			return 0;
		}

		int ev_unset( lua_State* L )
		{
			auto* ud = static_cast<event_handle_ud*>( luaL_checkudata( L, 1, k_event_handle_mt ) );
			luaL_checktype( L, 2, LUA_TFUNCTION );
			if ( auto* s = get_script( L ) ) event_remove_fn( L, *s, ud->name, 2 );
			return 0;
		}

		int ev_call_method( lua_State* L )
		{
			auto* ud = static_cast<event_handle_ud*>( luaL_checkudata( L, 1, k_event_handle_mt ) );
			const int nargs = std::max( 0, lua_gettop( L ) - 1 );
			if ( auto* s = get_script( L ) ) fire_script_event( *s, ud->name, nargs );
			return 0;
		}

		int ev_metamethod_call( lua_State* L )
		{
			auto* ud = static_cast<event_handle_ud*>( luaL_checkudata( L, 1, k_event_handle_mt ) );
			luaL_checktype( L, 2, LUA_TFUNCTION );
			auto* s = get_script( L );
			if ( !s ) return 0;
			if ( lua_isnoneornil( L, 3 ) )
			{
				auto& vec = s->events[ ud->name ];
				if ( event_has_fn( L, vec, 2 ) )
					event_remove_fn( L, *s, ud->name, 2 );
				else
					event_add_fn( L, *s, ud->name, 2 );
			}
			else if ( lua_toboolean( L, 3 ) != 0 )
			{
				event_add_fn( L, *s, ud->name, 2 );
			}
			else
			{
				event_remove_fn( L, *s, ud->name, 2 );
			}
			return 0;
		}

		int events_index( lua_State* L )
		{
			const char* name = luaL_checkstring( L, 2 );
			auto* mem = lua_newuserdata( L, sizeof( event_handle_ud ) );
			new ( mem ) event_handle_ud{ name };
			luaL_getmetatable( L, k_event_handle_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		// --- Global print helpers ---
		std::string join_lua_args( lua_State* L, int start = 1 )
		{
			std::string out;
			const int top = lua_gettop( L );
			for ( int i = start; i <= top; ++i )
			{
				if ( i > start ) out += "\t";
				lua_getglobal( L, "tostring" );
				lua_pushvalue( L, i );
				if ( lua_pcall( L, 1, 1, 0 ) == 0 && lua_isstring( L, -1 ) )
					out += lua_tostring( L, -1 );
				else
					out += "<unprintable>";
				lua_pop( L, 1 );
			}
			return out;
		}

		int l_print( lua_State* L )
		{
			const auto msg = join_lua_args( L, 1 );
			auto* s = get_script( L );
			auto* h = get_host( L );
			const std::string sname = s ? s->name : "lua";
			if ( h ) h->push_log( sname, msg, false );
			velocity::debug::log( "[lua:%s] %s", sname.c_str( ), msg.c_str( ) );
			return 0;
		}

		int l_print_raw( lua_State* L )
		{
			const auto msg = join_lua_args( L, 1 );
			if ( auto* h = get_host( L ) ) h->push_log( "", msg, false );
			velocity::debug::log( "%s", msg.c_str( ) );
			return 0;
		}

		// --- common.* ---
		int l_common_get_date( lua_State* L )
		{
			const char* fmt = luaL_checkstring( L, 1 );
			const std::time_t t = lua_isnoneornil( L, 2 ) ? std::time( nullptr ) : static_cast<std::time_t>( luaL_checknumber( L, 2 ) );
			std::tm tm_val{};
			localtime_r( &t, &tm_val );
			char buf[ 256 ]{};
			const auto n = std::strftime( buf, sizeof( buf ), fmt, &tm_val );
			lua_pushlstring( L, buf, n );
			return 1;
		}

		int l_common_get_unixtime( lua_State* L )
		{
			lua_pushnumber( L, static_cast<double>( std::time( nullptr ) ) );
			return 1;
		}

		int l_common_get_timestamp( lua_State* L )
		{
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
			lua_pushnumber( L, static_cast<double>( ms ) );
			return 1;
		}

		int l_common_get_system_time( lua_State* L )
		{
			const std::time_t t = std::time( nullptr );
			std::tm tm_val{};
			localtime_r( &t, &tm_val );
			lua_newtable( L );
			lua_pushinteger( L, tm_val.tm_year + 1900 ); lua_setfield( L, -2, "year" );
			lua_pushinteger( L, tm_val.tm_mon + 1 ); lua_setfield( L, -2, "month" );
			lua_pushinteger( L, tm_val.tm_mday ); lua_setfield( L, -2, "day" );
			lua_pushinteger( L, tm_val.tm_hour ); lua_setfield( L, -2, "hours" );
			lua_pushinteger( L, tm_val.tm_min ); lua_setfield( L, -2, "minutes" );
			lua_pushinteger( L, tm_val.tm_sec ); lua_setfield( L, -2, "seconds" );
			return 1;
		}

		int l_common_get_product_version( lua_State* L )
		{
			lua_pushinteger( L, 2 );
			return 1;
		}

		int l_common_get_game_directory( lua_State* L )
		{
			std::error_code ec;
			const auto cwd = std::filesystem::current_path( ec );
			lua_pushstring( L, cwd.string( ).c_str( ) );
			return 1;
		}

		int l_common_get_map_data( lua_State* L )
		{
			const auto map = velocity::game::current_map_name( );
			lua_newtable( L );
			lua_pushstring( L, map.c_str( ) ); lua_setfield( L, -2, "name" );
			lua_pushstring( L, map.c_str( ) ); lua_setfield( L, -2, "shortname" );
			lua_pushstring( L, "" ); lua_setfield( L, -2, "group" );
			return 1;
		}

		int l_common_get_username( lua_State* L )
		{
			const char* user = std::getenv( "USER" );
			lua_pushstring( L, user ? user : "velocity" );
			return 1;
		}

		int l_common_get_config_name( lua_State* L )
		{
			lua_pushstring( L, "default" );
			return 1;
		}

		int l_common_get_active_scripts( lua_State* L )
		{
			const auto list = g_engine.list_scripts( );
			lua_newtable( L );
			int idx = 1;
			for ( const auto& s : list )
			{
				if ( s.loaded )
				{
					lua_pushstring( L, s.name.c_str( ) );
					lua_rawseti( L, -2, idx++ );
				}
			}
			return 1;
		}

		int l_common_get_mouse_wheel_delta( lua_State* L )
		{
			lua_pushnumber( L, xui::ctx( ).input.scroll_delta );
			return 1;
		}

		int l_common_reload_script( lua_State* L )
		{
			if ( auto* s = get_script( L ) ) s->pending_reload = true;
			return 0;
		}

		int l_common_unload_script( lua_State* L )
		{
			if ( auto* s = get_script( L ) ) s->pending_unload = true;
			return 0;
		}

		int l_common_add_event( lua_State* L )
		{
			const char* text = luaL_checkstring( L, 1 );
			auto* s = get_script( L );
			if ( auto* h = get_host( L ) )
			{
				h->push_log( s ? s->name : "event", text, false );
				h->push_notify( s ? s->name : "velocity", text, 3.5f );
			}
			return 0;
		}

		int l_common_add_notify( lua_State* L )
		{
			const char* title = luaL_checkstring( L, 1 );
			const char* text = luaL_checkstring( L, 2 );
			const float dur = static_cast<float>( std::clamp( luaL_optnumber( L, 3, 4.0 ), 0.5, 30.0 ) );
			if ( auto* h = get_host( L ) ) h->push_notify( title, text, dur );
			return 0;
		}

		int l_common_is_button_down( lua_State* L )
		{
			const int key = static_cast<int>( luaL_checkinteger( L, 1 ) );
			lua_pushboolean( L, xui::ctx( ).input.key_down( key ) ? 1 : 0 );
			return 1;
		}

		int l_common_is_button_released( lua_State* L )
		{
			const int key = static_cast<int>( luaL_checkinteger( L, 1 ) );
			const auto rels = xui::ctx( ).input.key_releases( );
			const bool found = std::find( rels.begin( ), rels.end( ), key ) != rels.end( );
			lua_pushboolean( L, found ? 1 : 0 );
			return 1;
		}

		int l_common_get_clipboard( lua_State* L )
		{
			const std::unique_ptr<char, decltype( &SDL_free )> text( SDL_GetClipboardText( ), SDL_free );
			lua_pushstring( L, text ? text.get( ) : "" );
			return 1;
		}

		int l_common_set_clipboard( lua_State* L )
		{
			const char* text = luaL_checkstring( L, 1 );
			lua_pushboolean( L, SDL_SetClipboardText( text ) ? 1 : 0 );
			return 1;
		}

		int l_common_is_in_thirdperson( lua_State* L )
		{
			const bool tp = settings::g_misc.m_camera.thirdperson.value && settings::g_misc.m_camera.thirdperson.bind.active;
			lua_pushboolean( L, tp ? 1 : 0 );
			return 1;
		}

		int l_common_play_sound( lua_State* L )
		{
			int sound_id = 0;
			if ( lua_type( L, 1 ) == LUA_TNUMBER )
			{
				sound_id = static_cast<int>( lua_tointeger( L, 1 ) );
			}
			else if ( lua_type( L, 1 ) == LUA_TSTRING )
			{
				const std::string_view q = lua_tostring( L, 1 );
				sound_id = -1;
				for ( std::size_t i = 0; i < systems::sound::paths.size( ); ++i )
				{
					if ( systems::sound::paths[ i ].find( q ) != std::string_view::npos )
					{
						sound_id = static_cast<int>( i );
						break;
					}
				}
			}
			const float vol = static_cast<float>( std::clamp( luaL_optnumber( L, 2, 100.0 ), 0.0, 100.0 ) );
			lua_pushboolean( L, sound_id >= 0 && systems::sound::play( sound_id, vol ) ? 1 : 0 );
			return 1;
		}

		int l_common_get_camera_position( lua_State* L )
		{
			const auto& cam = velocity::game::visual_camera;
			push_vec3( L, cam.origin.x, cam.origin.y, cam.origin.z );
			return 1;
		}

		int l_common_get_camera_angles( lua_State* L )
		{
			const auto& cam = velocity::game::visual_camera;
			push_vec3( L, cam.angles.x, cam.angles.y, cam.angles.z );
			return 1;
		}

		int l_common_get_fps( lua_State* L )
		{
			const float dt = xdraw::delta_time( );
			lua_pushnumber( L, dt > 1e-6f ? ( 1.0 / static_cast<double>( dt ) ) : 0.0 );
			return 1;
		}

		// --- utils.* ---
		std::mt19937& lua_rng( )
		{
			static std::mt19937 rng{ std::random_device{ }( ) };
			return rng;
		}

		int l_utils_console_exec( lua_State* L )
		{
			std::string cmd = luaL_checkstring( L, 1 );
			const int top = lua_gettop( L );
			for ( int i = 2; i <= top; ++i )
			{
				cmd += " ";
				lua_getglobal( L, "tostring" );
				lua_pushvalue( L, i );
				if ( lua_pcall( L, 1, 1, 0 ) == 0 && lua_isstring( L, -1 ) )
					cmd += lua_tostring( L, -1 );
				lua_pop( L, 1 );
			}
			( void )velocity::game::execute_server_command( cmd );
			return 0;
		}

		int l_utils_execute_after( lua_State* L )
		{
			const double seconds = luaL_checknumber( L, 1 );
			if ( !std::isfinite( seconds ) || seconds > 31536000.0 ) return luaL_error( L, "invalid timer delay" );
			const double delay_s = std::max( 0.0, seconds );
			luaL_checktype( L, 2, LUA_TFUNCTION );
			auto* s = get_script( L );
			if ( !s ) return 0;
			if ( s->timers.size( ) >= 4096 || lua_gettop( L ) > 258 ) return luaL_error( L, "timer limit exceeded" );
			scheduled_task task{};
			task.id = s->next_timer_id++;
			task.arg_refs.reserve( lua_gettop( L ) - 2 );
			task.due = std::chrono::steady_clock::now( ) +
					   std::chrono::duration_cast<std::chrono::steady_clock::duration>( std::chrono::duration<double>( delay_s ) );
			lua_pushvalue( L, 2 );
			task.fn_ref = luaL_ref( L, LUA_REGISTRYINDEX );
			const int top = lua_gettop( L );
			for ( int i = 3; i <= top; ++i )
			{
				lua_pushvalue( L, i );
				task.arg_refs.push_back( luaL_ref( L, LUA_REGISTRYINDEX ) );
			}
			s->next_due = std::min( s->next_due, task.due );
			s->timers.push_back( std::move( task ) );
			lua_pushnumber( L, static_cast<double>( s->timers.back( ).id ) );
			return 1;
		}

		int l_cancel_timer( lua_State* L )
		{
			const double id = luaL_checknumber( L, 1 );
			auto* script = get_script( L );
			if ( !script ) return 0;
			for ( auto* queue : { &script->timers, &script->due_tasks } )
			{
				const auto it = std::find_if( queue->begin( ), queue->end( ), [&]( const scheduled_task& t ) {
					return t.fn_ref != LUA_NOREF && static_cast<double>( t.id ) == id;
				} );
				if ( it == queue->end( ) ) continue;
				luaL_unref( L, LUA_REGISTRYINDEX, it->fn_ref );
				for ( const int ref : it->arg_refs ) luaL_unref( L, LUA_REGISTRYINDEX, ref );
				it->fn_ref = LUA_NOREF;
				if ( queue == &script->timers ) queue->erase( it );
				lua_pushboolean( L, 1 );
				return 1;
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int l_utils_random_int( lua_State* L )
		{
			int lo = static_cast<int>( luaL_checkinteger( L, 1 ) );
			int hi = static_cast<int>( luaL_checkinteger( L, 2 ) );
			if ( lo > hi ) std::swap( lo, hi );
			std::uniform_int_distribution<int> dist( lo, hi );
			lua_pushinteger( L, dist( lua_rng( ) ) );
			return 1;
		}

		int l_utils_random_float( lua_State* L )
		{
			double lo = luaL_checknumber( L, 1 );
			double hi = luaL_checknumber( L, 2 );
			if ( lo > hi ) std::swap( lo, hi );
			std::uniform_real_distribution<double> dist( lo, hi );
			lua_pushnumber( L, dist( lua_rng( ) ) );
			return 1;
		}

		int l_utils_random_seed( lua_State* L )
		{
			lua_rng( ).seed( static_cast<std::uint32_t>( luaL_checknumber( L, 1 ) ) );
			return 0;
		}

		// --- files.* ---
		std::filesystem::path resolve_script_path( std::string_view raw )
		{
			std::filesystem::path p( raw );
			if ( p.is_absolute( ) ) return p;
			return g_engine.scripts_directory( ) / p;
		}

		int l_files_create_folder( lua_State* L )
		{
			const char* path = luaL_checkstring( L, 1 );
			std::error_code ec;
			const bool ok = std::filesystem::create_directories( resolve_script_path( path ), ec ) || !ec;
			lua_pushboolean( L, ok ? 1 : 0 );
			return 1;
		}

		int l_files_read( lua_State* L )
		{
			const char* path = luaL_checkstring( L, 1 );
			std::ifstream in( resolve_script_path( path ), std::ios::binary | std::ios::ate );
			if ( !in )
			{
				lua_pushnil( L );
				return 1;
			}
			const auto sz = in.tellg( );
			if ( sz < 0 || sz > 32 * 1024 * 1024 )
			{
				lua_pushnil( L );
				return 1;
			}
			std::string buf( static_cast<std::size_t>( sz ), '\0' );
			in.seekg( 0 );
			if ( sz > 0 && !in.read( buf.data( ), sz ) )
			{
				lua_pushnil( L );
				return 1;
			}
			lua_pushlstring( L, buf.data( ), buf.size( ) );
			return 1;
		}

		int l_files_write( lua_State* L )
		{
			const char* path = luaL_checkstring( L, 1 );
			std::size_t len = 0;
			const char* data = luaL_checklstring( L, 2, &len );
			const auto full = resolve_script_path( path );
			std::error_code ec;
			if ( full.has_parent_path( ) ) std::filesystem::create_directories( full.parent_path( ), ec );
			std::ofstream out( full, std::ios::binary | std::ios::trunc );
			if ( !out )
			{
				lua_pushboolean( L, 0 );
				return 1;
			}
			out.write( data, static_cast<std::streamsize>( len ) );
			lua_pushboolean( L, out.good( ) ? 1 : 0 );
			return 1;
		}

		int l_files_get_crc32( lua_State* L )
		{
			const char* path = luaL_checkstring( L, 1 );
			std::ifstream in( resolve_script_path( path ), std::ios::binary | std::ios::ate );
			if ( !in )
			{
				lua_pushnil( L );
				return 1;
			}
			const auto sz = in.tellg( );
			if ( sz < 0 || sz > 32 * 1024 * 1024 )
			{
				lua_pushnil( L );
				return 1;
			}
			std::vector<std::uint8_t> buf( static_cast<std::size_t>( sz ) );
			in.seekg( 0 );
			if ( sz > 0 && !in.read( reinterpret_cast<char*>( buf.data( ) ), sz ) )
			{
				lua_pushnil( L );
				return 1;
			}
			lua_pushnumber( L, static_cast<double>( compute_crc32( buf.data( ), buf.size( ) ) ) );
			return 1;
		}

		// --- json.* ---
		int l_json_parse( lua_State* L )
		{
			std::size_t len = 0;
			const char* text = luaL_checklstring( L, 1, &len );
			try
			{
				const auto parsed = nlohmann::json::parse( text, text + len );
				push_json_value( L, parsed );
				return 1;
			}
			catch ( const std::exception& ex )
			{
				return luaL_error( L, "json.parse error: %s", ex.what( ) );
			}
		}

		int l_json_stringify( lua_State* L )
		{
			const auto j = lua_to_json( L, 1 );
			const auto s = j.dump( );
			lua_pushlstring( L, s.data( ), s.size( ) );
			return 1;
		}

		// --- db.* (persistent per-script JSON key-value store) ---
		nlohmann::json load_script_db( const script_instance* s )
		{
			if ( !s || s->db_path.empty( ) ) return nlohmann::json::object( );
			std::ifstream in( s->db_path );
			if ( !in ) return nlohmann::json::object( );
			try
			{
				auto j = nlohmann::json::parse( in );
				return j.is_object( ) ? j : nlohmann::json::object( );
			}
			catch ( ... )
			{
				return nlohmann::json::object( );
			}
		}

		void save_script_db( const script_instance* s, const nlohmann::json& j )
		{
			if ( !s || s->db_path.empty( ) ) return;
			std::error_code ec;
			if ( s->db_path.has_parent_path( ) ) std::filesystem::create_directories( s->db_path.parent_path( ), ec );
			std::ofstream out( s->db_path, std::ios::trunc );
			if ( out ) out << j.dump( 2 );
		}

		int db_index( lua_State* L )
		{
			const char* key = luaL_checkstring( L, 2 );
			const auto j = load_script_db( get_script( L ) );
			const auto it = j.find( key );
			if ( it == j.end( ) )
			{
				lua_pushnil( L );
				return 1;
			}
			push_json_value( L, *it );
			return 1;
		}

		int db_newindex( lua_State* L )
		{
			const char* key = luaL_checkstring( L, 2 );
			auto* s = get_script( L );
			auto j = load_script_db( s );
			if ( lua_isnil( L, 3 ) )
				j.erase( key );
			else
				j[ key ] = lua_to_json( L, 3 );
			save_script_db( s, j );
			return 0;
		}

		// --- cvar.* ---
		struct cvar_ud {
			std::string name;
		};

		int cvar_gc( lua_State* L )
		{
			auto* ud = static_cast<cvar_ud*>( luaL_checkudata( L, 1, k_cvar_mt ) );
			ud->~cvar_ud( );
			return 0;
		}

		int cvar_int( lua_State* L )
		{
			auto* ud = static_cast<cvar_ud*>( luaL_checkudata( L, 1, k_cvar_mt ) );
			const auto ref = velocity::game::find_convar( ud->name );
			if ( !lua_isnoneornil( L, 2 ) )
			{
				const int v = static_cast<int>( luaL_checkinteger( L, 2 ) );
				if ( !ref.set_integer( v ) ) ( void )ref.set_boolean( v != 0 );
				return 0;
			}
			if ( const auto iv = ref.integer( ) ) { lua_pushinteger( L, *iv ); return 1; }
			if ( const auto bv = ref.boolean( ) ) { lua_pushinteger( L, *bv ? 1 : 0 ); return 1; }
			if ( const auto fv = ref.real( ) ) { lua_pushinteger( L, static_cast<int>( *fv ) ); return 1; }
			lua_pushinteger( L, 0 );
			return 1;
		}

		int cvar_float( lua_State* L )
		{
			auto* ud = static_cast<cvar_ud*>( luaL_checkudata( L, 1, k_cvar_mt ) );
			const auto ref = velocity::game::find_convar( ud->name );
			if ( !lua_isnoneornil( L, 2 ) )
			{
				const float v = static_cast<float>( luaL_checknumber( L, 2 ) );
				( void )ref.set_real( v );
				return 0;
			}
			if ( const auto fv = ref.real( ) ) { lua_pushnumber( L, *fv ); return 1; }
			if ( const auto iv = ref.integer( ) ) { lua_pushnumber( L, *iv ); return 1; }
			if ( const auto bv = ref.boolean( ) ) { lua_pushnumber( L, *bv ? 1.0 : 0.0 ); return 1; }
			lua_pushnumber( L, 0.0 );
			return 1;
		}

		int cvar_string( lua_State* L )
		{
			auto* ud = static_cast<cvar_ud*>( luaL_checkudata( L, 1, k_cvar_mt ) );
			if ( !lua_isnoneornil( L, 2 ) )
			{
				const std::string cmd = ud->name + " " + luaL_checkstring( L, 2 );
				( void )velocity::game::execute_server_command( cmd );
				return 0;
			}
			const auto ref = velocity::game::find_convar( ud->name );
			if ( const auto iv = ref.integer( ) ) { lua_pushstring( L, std::to_string( *iv ).c_str( ) ); return 1; }
			if ( const auto fv = ref.real( ) ) { lua_pushstring( L, std::to_string( *fv ).c_str( ) ); return 1; }
			if ( const auto bv = ref.boolean( ) ) { lua_pushstring( L, *bv ? "1" : "0" ); return 1; }
			lua_pushstring( L, "" );
			return 1;
		}

		int cvar_call( lua_State* L )
		{
			auto* ud = static_cast<cvar_ud*>( luaL_checkudata( L, 1, k_cvar_mt ) );
			std::string cmd = ud->name;
			const int top = lua_gettop( L );
			for ( int i = 2; i <= top; ++i )
			{
				cmd += " ";
				lua_getglobal( L, "tostring" );
				lua_pushvalue( L, i );
				if ( lua_pcall( L, 1, 1, 0 ) == 0 && lua_isstring( L, -1 ) )
					cmd += lua_tostring( L, -1 );
				lua_pop( L, 1 );
			}
			( void )velocity::game::execute_server_command( cmd );
			return 0;
		}

		int cvar_table_index( lua_State* L )
		{
			const char* name = luaL_checkstring( L, 2 );
			auto* mem = lua_newuserdata( L, sizeof( cvar_ud ) );
			new ( mem ) cvar_ud{ name };
			luaL_getmetatable( L, k_cvar_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		// --- globals.* ---
		int globals_index( lua_State* L )
		{
			const std::string_view k = luaL_checkstring( L, 2 );
			if ( k == "frametime" || k == "absoluteframetime" )
			{
				lua_pushnumber( L, xdraw::delta_time( ) );
				return 1;
			}
			if ( k == "framecount" )
			{
				auto* host = get_host( L );
				lua_pushnumber( L, host ? static_cast<double>( host->frame_count ) : 0.0 );
				return 1;
			}
			if ( k == "realtime" || k == "curtime" || k == "tickcount" || k == "client_tick" || k == "server_tick" )
			{
				auto* host = get_host( L );
				const double rt = host ? std::chrono::duration<double>( std::chrono::steady_clock::now( ) - host->start_time ).count( ) : 0.0;
				lua_pushnumber( L, k == "realtime" || k == "curtime" ? rt : std::floor( rt * 64.0 ) );
				return 1;
			}
			if ( k == "tickinterval" ) { lua_pushnumber( L, 1.0 / 64.0 ); return 1; }
			if ( k == "max_players" ) { lua_pushinteger( L, 64 ); return 1; }
			if ( k == "is_connected" || k == "is_in_game" )
			{
				const auto lp = velocity::game::latest_local_player( );
				lua_pushboolean( L, lp && lp->team >= 1 );
				return 1;
			}
			if ( k == "choked_commands" || k == "commandack" || k == "commandack_prev" || k == "last_outgoing_command" ||
				 k == "delta_tick" || k == "clock_offset" )
			{
				lua_pushinteger( L, 0 );
				return 1;
			}
			lua_pushnil( L );
			return 1;
		}

		// --- panorama.* ---
		int l_panorama_loadstring( lua_State* L )
		{
			const char* js = luaL_checkstring( L, 1 );
			velocity::game::panorama_scripts::enqueue_main_menu( js );
			lua_pushboolean( L, 1 );
			return 1;
		}
	} // namespace

	void fire_script_event( script_instance& script, const std::string& name, int nargs_on_stack )
	{
		if ( !script.L ) return;
		lua_State* L = script.L;
		const auto it = script.events.find( name );
		if ( it == script.events.end( ) || it->second.empty( ) )
		{
			if ( nargs_on_stack > 0 ) lua_pop( L, nargs_on_stack );
			return;
		}
		const int arg_base = lua_gettop( L ) - nargs_on_stack + 1;
		// Keep functions alive even when a callback clears the list and Lua reuses its registry IDs.
		const int count = static_cast<int>( it->second.size( ) );
		if ( !lua_checkstack( L, count + nargs_on_stack + 1 ) )
		{
			script.last_error = "event stack full";
			lua_settop( L, arg_base - 1 );
			return;
		}
		const int base = lua_gettop( L );
		for ( const int ref : it->second ) lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
		for ( int i = 1; i <= count; ++i )
		{
			if ( i != count ) lua_pushvalue( L, base + i );
			for ( int a = 0; a < nargs_on_stack; ++a ) lua_pushvalue( L, arg_base + a );
			safe_pcall( L, nargs_on_stack, 0, name.c_str( ) );
		}
		lua_settop( L, arg_base - 1 );
	}

	void fire_script_event_with_payload( script_instance& script, const game_event_payload& payload )
	{
		if ( !script.L ) return;
		const auto it = script.events.find( payload.name );
		if ( it == script.events.end( ) || it->second.empty( ) ) return;

		lua_State* L = script.L;
		lua_newtable( L );
		for ( const auto& [ k, v ] : payload.strings )
		{
			lua_pushlstring( L, v.data( ), v.size( ) );
			lua_setfield( L, -2, k.c_str( ) );
		}
		for ( const auto& [ k, v ] : payload.numbers )
		{
			lua_pushnumber( L, v );
			lua_setfield( L, -2, k.c_str( ) );
		}
		for ( const auto& [ k, v ] : payload.bools )
		{
			lua_pushboolean( L, v ? 1 : 0 );
			lua_setfield( L, -2, k.c_str( ) );
		}
		fire_script_event( script, payload.name, 1 );
	}

	void register_core_modules( lua_State* L )
	{
		// Global print / print_raw / print_dev
		lua_pushcfunction( L, l_print ); lua_setglobal( L, "print" );
		lua_pushcfunction( L, l_print_raw ); lua_setglobal( L, "print_raw" );
		lua_pushcfunction( L, l_print ); lua_setglobal( L, "print_dev" );

		// EventHandle metatable & events global
		luaL_newmetatable( L, k_event_handle_mt );
		lua_pushcfunction( L, ev_gc ); lua_setfield( L, -2, "__gc" );
		lua_pushcfunction( L, ev_metamethod_call ); lua_setfield( L, -2, "__call" );
		lua_newtable( L );
		constexpr const char* inspect_methods[]{ "count", "has", "clear" };
		for ( int i = 0; i < 3; ++i )
		{
			lua_pushinteger( L, i );
			lua_pushcclosure( L, ev_inspect, 1 );
			lua_setfield( L, -2, inspect_methods[ i ] );
		}
		lua_pushcfunction( L, ev_set ); lua_setfield( L, -2, "set" );
		lua_pushcfunction( L, ev_unset ); lua_setfield( L, -2, "unset" );
		lua_pushcfunction( L, ev_call_method ); lua_setfield( L, -2, "call" );
		lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		lua_newtable( L );
		lua_newtable( L );
		lua_pushcfunction( L, events_index );
		lua_setfield( L, -2, "__index" );
		lua_setmetatable( L, -2 );
		lua_setglobal( L, "events" );

		// common
		static constexpr luaL_Reg common_funcs[]{
			{ "get_date", l_common_get_date },
			{ "get_unixtime", l_common_get_unixtime },
			{ "get_timestamp", l_common_get_timestamp },
			{ "get_system_time", l_common_get_system_time },
			{ "get_product_version", l_common_get_product_version },
			{ "get_game_directory", l_common_get_game_directory },
			{ "get_map_data", l_common_get_map_data },
			{ "get_username", l_common_get_username },
			{ "get_config_name", l_common_get_config_name },
			{ "get_active_scripts", l_common_get_active_scripts },
			{ "get_mouse_wheel_delta", l_common_get_mouse_wheel_delta },
			{ "reload_script", l_common_reload_script },
			{ "unload_script", l_common_unload_script },
			{ "add_event", l_common_add_event },
			{ "add_notify", l_common_add_notify },
			{ "is_button_down", l_common_is_button_down },
			{ "is_button_released", l_common_is_button_released },
			{ "get_clipboard", l_common_get_clipboard },
			{ "set_clipboard", l_common_set_clipboard },
			{ "is_in_thirdperson", l_common_is_in_thirdperson },
			{ "play_sound", l_common_play_sound },
			{ "get_camera_position", l_common_get_camera_position },
			{ "get_camera_angles", l_common_get_camera_angles },
			{ "get_fps", l_common_get_fps },
			{ nullptr, nullptr }
		};
		lua_newtable( L );
		for ( const auto& f : common_funcs )
		{
			if ( !f.name ) break;
			lua_pushcfunction( L, f.func );
			lua_setfield( L, -2, f.name );
		}
		lua_setglobal( L, "common" );

		// utils
		static constexpr luaL_Reg utils_funcs[]{
			{ "console_exec", l_utils_console_exec },
			{ "execute_after", l_utils_execute_after },
			{ "cancel_timer", l_cancel_timer },
			{ "random_int", l_utils_random_int },
			{ "random_float", l_utils_random_float },
			{ "random_seed", l_utils_random_seed },
			{ nullptr, nullptr }
		};
		lua_newtable( L );
		for ( const auto& f : utils_funcs )
		{
			if ( !f.name ) break;
			lua_pushcfunction( L, f.func );
			lua_setfield( L, -2, f.name );
		}
		lua_setglobal( L, "utils" );

		// files
		static constexpr luaL_Reg files_funcs[]{
			{ "create_folder", l_files_create_folder },
			{ "read", l_files_read },
			{ "write", l_files_write },
			{ "get_crc32", l_files_get_crc32 },
			{ nullptr, nullptr }
		};
		lua_newtable( L );
		for ( const auto& f : files_funcs )
		{
			if ( !f.name ) break;
			lua_pushcfunction( L, f.func );
			lua_setfield( L, -2, f.name );
		}
		lua_setglobal( L, "files" );

		// json
		lua_newtable( L );
		lua_pushcfunction( L, l_json_parse ); lua_setfield( L, -2, "parse" );
		lua_pushcfunction( L, l_json_stringify ); lua_setfield( L, -2, "stringify" );
		lua_setglobal( L, "json" );

		// db
		lua_newtable( L );
		lua_newtable( L );
		lua_pushcfunction( L, db_index ); lua_setfield( L, -2, "__index" );
		lua_pushcfunction( L, db_newindex ); lua_setfield( L, -2, "__newindex" );
		lua_setmetatable( L, -2 );
		lua_setglobal( L, "db" );

		// cvar
		luaL_newmetatable( L, k_cvar_mt );
		lua_pushcfunction( L, cvar_gc ); lua_setfield( L, -2, "__gc" );
		lua_newtable( L );
		lua_pushcfunction( L, cvar_int ); lua_setfield( L, -2, "int" );
		lua_pushcfunction( L, cvar_float ); lua_setfield( L, -2, "float" );
		lua_pushcfunction( L, cvar_string ); lua_setfield( L, -2, "string" );
		lua_pushcfunction( L, cvar_call ); lua_setfield( L, -2, "call" );
		lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		lua_newtable( L );
		lua_newtable( L );
		lua_pushcfunction( L, cvar_table_index ); lua_setfield( L, -2, "__index" );
		lua_setmetatable( L, -2 );
		lua_setglobal( L, "cvar" );

		// globals
		lua_newtable( L );
		lua_newtable( L );
		lua_pushcfunction( L, globals_index ); lua_setfield( L, -2, "__index" );
		lua_setmetatable( L, -2 );
		lua_setglobal( L, "globals" );

		// panorama
		lua_newtable( L );
		lua_pushcfunction( L, l_panorama_loadstring ); lua_setfield( L, -2, "loadstring" );
		lua_setglobal( L, "panorama" );
	}

} // namespace velocity::lua::detail
