#include <core/systems/events.hpp>
#include <core/systems/lua/lua_engine.hpp>
#include <core/systems/commands.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/round_context.hpp>
#include <core/systems/view.hpp>
#include <core/systems/schemas.hpp>
#include <core/features/misc/other.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/features/misc/shot_logs.hpp>
#include <utilities/addresses/event_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <core/systems/convars.hpp>
#include <utilities/debug_log.hpp>
#include <array>
#include <mutex>

namespace systems {
	std::optional<event_key> event_key::make( const char* name )
	{
		if ( !name || !*name || strnlen( name, 65 ) > 64 )
		{
			return { };
		}
		using make_fn = std::uint32_t ( * )( const char* );
		static std::atomic<make_fn> cached{ };
		auto make = cached.load( std::memory_order_acquire );
		if ( !make )
		{
			make =
				reinterpret_cast<make_fn>( memory::get_module_export( "libtier0.so:_ZN15CUtlStringToken4MakeEPKc" ) );
			if ( make )
			{
				cached.store( make, std::memory_order_release );
			}
		}
		return make ? std::optional<event_key>( event_key{ make( name ), 0, name } ) : std::nullopt;
	}
	bool game_event::ready( ) const
	{
		return m_event && m_vtable && memory::safe_read<std::uintptr_t>( m_event ) == m_vtable;
	}
	bool game_event::get_bool( const event_key& key, bool fallback ) const
	{
		const auto fn =
			function<bool ( * )( std::uintptr_t, const event_key*, bool )>( linux_event_data::get_bool_slot, key );
		return fn ? fn( m_event, &key, fallback ) : fallback;
	}
	int game_event::get_int( const event_key& key, int fallback ) const
	{
		const auto fn =
			function<int ( * )( std::uintptr_t, const event_key*, int )>( linux_event_data::get_int_slot, key );
		return fn ? fn( m_event, &key, fallback ) : fallback;
	}
	float game_event::get_float( const event_key& key, float fallback ) const
	{
		const auto fn =
			function<float ( * )( std::uintptr_t, const event_key*, float )>( linux_event_data::get_float_slot, key );
		return fn ? fn( m_event, &key, fallback ) : fallback;
	}
	const char* game_event::get_string( const event_key& key, const char* fallback ) const
	{
		const auto fn = function<const char* ( * )( std::uintptr_t, const event_key*, const char* )>(
			linux_event_data::get_string_slot, key );
		const auto result = fn ? fn( m_event, &key, fallback ) : fallback;
		return result ? result : fallback;
	}
	std::uintptr_t game_event::get_controller( const event_key& key ) const
	{
		const auto fn = function<std::uintptr_t ( * )( std::uintptr_t, const event_key* )>(
			linux_event_data::get_controller_slot, key );
		return fn ? fn( m_event, &key ) : 0;
	}
	bool events::ready( ) const
	{
		return m_manager && memory::safe_read<std::uintptr_t>( m_manager ) == m_vtable &&
			   memory::safe_read<std::uintptr_t>( m_vtable + linux_event_data::add_listener_slot * 8 ) == m_add &&
			   memory::safe_read<std::uintptr_t>( m_vtable + linux_event_data::remove_listener_slot * 8 ) == m_remove;
	}
	bool events::initialize( std::uintptr_t manager, std::uintptr_t vtable, std::uintptr_t add, std::uintptr_t remove )
	{
		if ( !manager || !vtable || !add || !remove )
		{
			return false;
		}
		if ( m_manager && ( manager != m_manager || vtable != m_vtable || add != m_add || remove != m_remove ) )
		{
			if ( !shutdown( ) )
			{
				return false;
			}
		}
		m_manager = manager;
		m_vtable = vtable;
		m_add = add;
		m_remove = remove;
		return ready( );
	}
	bool events::register_listener( const char* name, handler_fn handler )
	{
		if ( !ready( ) || !name || !handler )
		{
			return false;
		}
		const auto length = strnlen( name, 65 );
		if ( !length || length > 64 || !std::all_of( name, name + length, []( unsigned char c ) {
				 return ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '_';
			 } ) )
		{
			return false;
		}
		const auto existing = std::find_if( m_listeners.begin( ), m_listeners.end( ),
											[ & ]( const auto& item ) { return item->name == name; } );
		if ( existing != m_listeners.end( ) )
		{
			return ( *existing )->handler == handler;
		}
		auto listener = std::make_unique<entry>( );
		listener->name = name;
		listener->handler = handler;
		m_listeners.reserve( m_listeners.size( ) + 1 );
		const auto result = reinterpret_cast<int ( * )( std::uintptr_t, event_listener*, const char*, bool )>( m_add )(
			m_manager, listener.get( ), listener->name.c_str( ), false );
		if ( result < 0 )
		{
			return false;
		}
		m_listeners.push_back( std::move( listener ) );
		return true;
	}
	bool events::unregister_listener( const char* name )
	{
		if ( !name || !ready( ) )
		{
			return false;
		}
		const auto found = std::find_if( m_listeners.begin( ), m_listeners.end( ),
										 [ & ]( const auto& item ) { return item->name == name; } );
		if ( found == m_listeners.end( ) )
		{
			return false;
		}
		reinterpret_cast<void ( * )( std::uintptr_t, event_listener* )>( m_remove )( m_manager, found->get( ) );
		m_listeners.erase( found );
		return true;
	}
	bool events::shutdown( )
	{
		if ( !m_listeners.empty( ) && !ready( ) )
		{
			return false;
		}
		for ( const auto& item : m_listeners )
		{
			reinterpret_cast<void ( * )( std::uintptr_t, event_listener* )>( m_remove )( m_manager, item.get( ) );
		}
		m_listeners.clear( );
		m_manager = m_vtable = m_add = m_remove = 0;
		return true;
	}
} // namespace systems
namespace velocity::game {
	namespace {
		std::atomic<std::uintptr_t> event_client{ }, event_table{ }, manager_storage{ }, manager_table{ }, manager_add{ }, manager_remove{ };
		struct engine_binding { std::uintptr_t object{}, table{}, command{}, set_info{}; };
		std::atomic<std::shared_ptr<const engine_binding>> runtime_engine;
		void discover_engine( )
		{
			if ( runtime_engine.load( std::memory_order_acquire ) ) return;
			static auto retry=std::chrono::steady_clock::time_point{};
			const auto now=std::chrono::steady_clock::now(); if(now<retry) return; retry=now+std::chrono::seconds(1);
			const auto module=memory::find_module("libengine2.so"); if(!module) return;
			const auto table=memory::find_vtable_by_rtti(module->base,"CEngineClient");
			const auto object=memory::get_module_interface("libengine2.so:Source2EngineToClient001");
			const auto command=table ? memory::safe_read<std::uintptr_t>(table+50*8).value_or(0) : 0;
			const auto set_info=memory::resolve_in_module(*module,"83 be 38 04 00 00 03 0f 85 ? ? ? ?");
			const auto code=[&](std::uintptr_t address,const char* pattern,std::size_t length) { return std::any_of(module->segments.begin(),module->segments.end(),[&](const auto& seg){return seg.executable && address>=seg.begin && address<=seg.end && length<=seg.end-address;}) && memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(address),length),pattern,address)==address; };
			if(!table || !object || memory::safe_read<std::uintptr_t>(object)!=table || !command || !set_info ||
				!code(command,"55 48 89 e5 41 55 41 54 49 89 d4 53 89 f3 48 83 ec 08",18) ||
				!code(command+0x30,"48 83 c4 08 4c 89 e2 89 de 5b 48 89 c7 41 5c 41 5d 5d e9 ? ? ? ?",24) ||
				!code(set_info+0x2a,"48 8b 86 40 04 00 00",7) || !code(set_info+0x8c,"48 8b 40 30 f6 c4 04",7) || !code(set_info+0xb4,"48 8b 52 30",4)) return;
			runtime_engine.store(std::make_shared<const engine_binding>(engine_binding{object,table,command,set_info}),std::memory_order_release);
		}
		std::mutex map_mutex;
		std::string map_name;
		struct map_binding { std::uintptr_t storage{}, table{}, base_table{}; std::uint32_t client_offset{}, name_offset{}; };
		std::optional<map_binding> discover_map_binding()
		{
			const auto module = memory::find_module( "libengine2.so" );
			if ( !module ) return {};
			const auto site = memory::resolve_in_module( *module, "48 8d 05 ? ? ? ? 48 8b 38 e8 ? ? ? ? 49 89 c4 48 8d 05 ? ? ? ? 4c 8b 28 4d 85 ed" );
			const auto table = memory::find_vtable_by_rtti( module->base, "CNetworkGameServer" );
			const auto base_table = memory::find_vtable_by_rtti( module->base, "CNetworkGameServerBase" );
			if ( !site || !table || !base_table ) return {};
			const auto rip = []( std::uintptr_t address, unsigned offset, unsigned length ) -> std::uintptr_t {
				const auto rel = memory::safe_read<std::int32_t>( address + offset );
				return rel ? std::uintptr_t( std::intptr_t( address + length ) + *rel ) : 0;
			};
			const auto storage = rip( site, 3, 7 ), accessor = rip( site + 10, 1, 5 );
			const auto in_segment = [&]( std::uintptr_t p, std::size_t n, bool executable, bool writable ) {
				return std::any_of( module->segments.begin(), module->segments.end(), [&]( const auto& s ) { return s.readable && (!executable || s.executable) && (!writable || s.writable) && p >= s.begin && p <= s.end && n <= s.end - p; } );
			};
			const auto getter = memory::safe_read<std::uintptr_t>( table + 25 * 8 ).value_or( 0 );
			if ( memory::safe_read<std::uintptr_t>( base_table + 25 * 8 ) != getter ) return {};
			if ( !in_segment( storage, 8, false, true ) || !in_segment( accessor, 8, true, false ) || !in_segment( getter, 22, true, false ) ) return {};
			std::array<std::byte, 8> a{}; std::array<std::byte, 22> b{};
			if ( !memory::copy_read( accessor, a.data(), a.size() ) || !memory::copy_read( getter, b.data(), b.size() ) ||
				memory::resolve_in_bytes( a, "48 8b 87 ? ? ? ? c3", accessor ) != accessor ||
				memory::resolve_in_bytes( b, "48 8b 87 ? ? ? ? 48 8d 15 ? ? ? ? 48 85 c0 48 0f 44 c2 c3", getter ) != getter ) return {};
			std::uint32_t client_offset{}, name_offset{};
			std::memcpy( &client_offset, a.data()+3, 4 ); std::memcpy( &name_offset, b.data()+3, 4 );
			if ( client_offset > 0x4000 || name_offset > 0x4000 || client_offset % 8 || name_offset % 8 ) return {};
			return map_binding{storage,table,base_table,client_offset,name_offset};
		}
		systems::event_key map_key;
		std::string normalize_map_name( std::string name )
		{
			const auto slash = name.find_last_of( "/\\" );
			if ( slash != std::string::npos ) name.erase( 0, slash + 1 );
			if ( name.ends_with( ".vpk" ) || name.ends_with( ".bsp" ) ) name.resize( name.size( ) - 4 );
			if ( name.empty( ) || name.size( ) > 128 || name.find_first_not_of( "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-" ) != std::string::npos ) return {};
			return name;
		}
		std::array<systems::event_key, 4> probe_keys;
		bool prepare_probe( )
		{
			constexpr const char* names[]{ "userid", "x", "y", "z" };
			for ( std::size_t i = 0; i < probe_keys.size( ); ++i )
			{
				const auto key = systems::event_key::make( names[ i ] );
				if ( !key )
				{
					return false;
				}
				probe_keys[ i ] = *key;
			}
			return true;
		}

		void probe_spawn( void* event )
		{
			( void )event;
		}
		bool is_local_controller( std::uintptr_t controller )
		{
			const auto* layout = current_player_bindings( );
			const auto local = latest_local_player( );
			const auto entities = runtime_entities( );
			const auto record = local && entities ? entities->by_handle( local->controller_handle ) : std::nullopt;
			return layout && record && record->object == controller &&
				memory::safe_read<std::uintptr_t>( controller ) == layout->controller_vtable;
		}
		void probe_fire( void* event )
		{
			const systems::game_event data( event, event_table.load( std::memory_order_acquire ) );
			if ( is_local_controller( data.get_controller( probe_keys[ 0 ] ) ) )
			{
				features::misc::g_shot_logs.fire( );
			}
			velocity::lua::game_event_payload p{ "weapon_fire", {}, {}, {} };
			p.numbers.emplace_back( "userid", static_cast<double>( data.get_int( probe_keys[ 0 ], 0 ) ) );
			velocity::lua::g_engine.enqueue_game_event( std::move( p ) );
		}
		void bullet_impact( void* event )
		{
			const systems::game_event data( event, event_table.load( std::memory_order_acquire ) );
			const float bx = data.get_float( probe_keys[ 1 ], NAN );
			const float by = data.get_float( probe_keys[ 2 ], NAN );
			const float bz = data.get_float( probe_keys[ 3 ], NAN );
			if ( is_local_controller( data.get_controller( probe_keys[ 0 ] ) ) )
				features::misc::g_shot_logs.impact( { bx, by, bz } );
			features::misc::g_impacts.on_bullet_impact( event, event_client.load( std::memory_order_acquire ) );
			velocity::lua::game_event_payload p{ "bullet_impact", {}, {}, {} };
			p.numbers.emplace_back( "userid", static_cast<double>( data.get_int( probe_keys[ 0 ], 0 ) ) );
			p.numbers.emplace_back( "x", bx );
			p.numbers.emplace_back( "y", by );
			p.numbers.emplace_back( "z", bz );
			velocity::lua::g_engine.enqueue_game_event( std::move( p ) );
		}
		void player_hurt( void* event )
		{
			features::misc::g_impacts.on_player_hurt( event, event_client.load( std::memory_order_acquire ) );
			velocity::lua::game_event_payload p{ "player_hurt", {}, {}, {} };
			const systems::game_event data( event, event_table.load( std::memory_order_acquire ) );
			p.numbers.emplace_back( "userid", static_cast<double>( data.get_int( probe_keys[ 0 ], 0 ) ) );
			velocity::lua::g_engine.enqueue_game_event( std::move( p ) );
		}
		void round_end( void* )
		{
			features::misc::other::on_round_end( );
			velocity::lua::g_engine.enqueue_game_event( { "round_end", {}, {}, {} } );
		}
		void round_start( void* )
		{
			features::misc::other::on_round_start( );
			velocity::lua::g_engine.enqueue_game_event( { "round_start", {}, {}, {} } );
		}
		void map_loaded( void* event )
		{
			const systems::game_event data( event, event_table.load( std::memory_order_acquire ) );
			auto name = normalize_map_name( memory::read_string( reinterpret_cast<std::uintptr_t>( data.get_string( map_key ) ), 256 ) );
			if ( name.empty( ) ) return;
			{
				std::lock_guard lock( map_mutex );
				map_name = name;
			}
			velocity::lua::game_event_payload p{ "level_init", {}, {}, {} };
			p.strings.emplace_back( "mapname", std::move( name ) );
			velocity::lua::g_engine.enqueue_game_event( std::move( p ) );
		}
		void map_unloaded( void* )
		{
			std::lock_guard lock( map_mutex );
			map_name.clear( );
		}
	} // namespace
	std::string current_map_name( )
	{
		std::lock_guard lock( map_mutex );
		// Discover the engine status command's map getter and validate its live owner.
		static auto next = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now( );
		if ( now >= next )
		{
			next = now + std::chrono::seconds( 1 );
			static std::optional<map_binding> binding;
			if ( !binding ) binding = discover_map_binding();
			const auto service = binding ? memory::safe_read<std::uintptr_t>( binding->storage ).value_or( 0 ) : 0;
			const auto server = service ? memory::safe_read<std::uintptr_t>( service + binding->client_offset ).value_or( 0 ) : 0;
			const auto table = server ? memory::safe_read<std::uintptr_t>( server ).value_or( 0 ) : 0;
			if ( table && ( table == binding->table || table == binding->base_table ) )
			{
				const auto pointer = memory::safe_read<std::uintptr_t>( server + binding->name_offset ).value_or( 0 );
				auto value = normalize_map_name( memory::read_string( pointer, 256 ) );
				if ( !value.empty( ) ) map_name = std::move( value );
			}
		}
		return map_name;
	}
	std::uintptr_t current_event_vtable( ) { return event_table.load( std::memory_order_acquire ); }
	void update_events( )
	{
		discover_engine( );
		if ( event_client.load( std::memory_order_acquire ) ) return;
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry ) return;
		retry = now + std::chrono::seconds( 1 );
		const auto client = memory::find_module( "libclient.so" );
		if ( !client ) return;
		const auto table = memory::find_vtable_by_rtti( client->base, "CGameEvent" );
		const auto manager_vt = memory::find_vtable_by_rtti( client->base, "CGameEventManager" );
		const auto storage_code = memory::resolve_in_module( *client, "48 89 1d ? ? ? ? 48 89 df 5b 41 5c 41 5d 41 5e 5d e9 ? ? ? ?" );
		const auto add_check = memory::resolve_in_module( *client, "41 83 f4 01 4c 89 f6 48 89 df 41 0f b6 cc e8 ? ? ? ?" );
		const auto remove_check = memory::resolve_in_module( *client, "48 8b 18 4c 3b 2b" );
		if ( !table || !manager_vt || !storage_code || !add_check || !remove_check ) return;
		const auto add = memory::safe_read<std::uintptr_t>( manager_vt + 4 * 8 ).value_or( 0 );
		const auto remove = memory::safe_read<std::uintptr_t>( manager_vt + 6 * 8 ).value_or( 0 );
		if ( add_check != add + 0xb1 || remove_check != remove + 0x8d ) return;
		auto valid = [&]( std::size_t slot, std::size_t offset, const char* pattern, std::size_t length ) {
			const auto fn = memory::safe_read<std::uintptr_t>( table + slot * 8 ).value_or( 0 );
			if ( !fn || !std::any_of( client->segments.begin( ), client->segments.end( ), [&]( const auto& seg ) { return seg.executable && fn >= seg.begin && fn + offset + length <= seg.end; } ) ) return false;
			const auto addr = fn + offset;
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( addr ), length ), pattern, addr ) == addr;
		};
		const auto controller = memory::safe_read<std::uintptr_t>( table + 17 * 8 ).value_or( 0 );
		const auto jump_target = [ & ]( std::size_t offset ) {
			const auto displacement = memory::safe_read<std::int32_t>( controller + offset + 1 );
			return displacement ? controller + offset + 5 + *displacement : std::uintptr_t{};
		};
		const bool controller_return = valid( 17, 0x54, "e9 ? ? ? ?", 5 ) ||
			( valid( 17, 0x4f, "c9 e9 ? ? ? ? 0f 1f 00 c9 0f b6 d0 a8 c0 0f 44 fa e9 ? ? ? ?", 23 ) &&
			  jump_target( 0x50 ) && jump_target( 0x50 ) == jump_target( 0x61 ) );
		if ( !valid( 7, 0x14, "8b 46 04 89 45 f4 48 8b 46 08", 10 ) ||
			 !valid( 8, 0x23, "e8 ? ? ? ?", 5 ) || !valid( 10, 0x23, "e8 ? ? ? ?", 5 ) ||
			 !valid( 11, 0x23, "e8 ? ? ? ?", 5 ) || !valid( 17, 0x10, "4c 8b 80 80 00 00 00", 7 ) ||
			 !controller_return ) return;
		const auto displacement = memory::safe_read<std::int32_t>( storage_code + 3 );
		if ( !displacement ) return;
		const auto storage = storage_code + 7 + *displacement;
		if ( !std::any_of( client->segments.begin( ), client->segments.end( ), [&]( const auto& seg ) { return seg.writable && storage >= seg.begin && storage + sizeof( std::uintptr_t ) <= seg.end; } ) ) return;
		unsigned matching_singletons{};
		for ( const auto site : memory::find_patterns( *client, "48 8d 3d ? ? ? ? e9 ? ? ? ? cc cc cc cc 48 85 f6 74" ) ) {
			const auto relative = memory::safe_read<std::int32_t>( site + 3 );
			if ( relative && site + 7 + *relative == storage + 0x10 ) ++matching_singletons;
		}
		if ( matching_singletons != 1 ) return;
		manager_storage.store( storage, std::memory_order_relaxed ); manager_table.store( manager_vt, std::memory_order_relaxed );
		manager_add.store( add, std::memory_order_relaxed ); manager_remove.store( remove, std::memory_order_relaxed );
		event_table.store( table, std::memory_order_release );
		event_client.store( client->base, std::memory_order_release );
	}

	void poll_events( )
	{
		const auto base = event_client.load( std::memory_order_acquire );
		if ( !base )
		{
			return;
		}
		static auto* listeners = new systems::events;
		static bool registered{ };
		if ( registered )
		{
			return;
		}
		static auto retry = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry )
		{
			return;
		}
		retry = now + std::chrono::seconds( 1 );
		const auto manager =
				memory::safe_read<std::uintptr_t>( manager_storage.load( std::memory_order_acquire ) ).value_or( 0 );
		const bool probe_ready = prepare_probe( );
		const bool listener_ready = listeners->initialize( manager, manager_table.load( std::memory_order_acquire ),
			manager_add.load( std::memory_order_acquire ), manager_remove.load( std::memory_order_acquire ) );
		if ( !probe_ready || !listener_ready )
		{
			return;
		}
		const auto register_one = [ & ]( const char* name, systems::events::handler_fn handler ) {
			const bool result = listeners->register_listener( name, handler );
			return result;
		};
		const bool impacts_ready = features::misc::g_impacts.initialize( );
		if ( !register_one( "round_start", &round_start ) || !register_one( "round_end", &round_end ) ||
			 !impacts_ready || !register_one( "player_hurt", &player_hurt ) ||
			 !register_one( "bullet_impact", &bullet_impact ) || !register_one( "player_spawn", &probe_spawn ) ||
			 !register_one( "weapon_fire", &probe_fire ) )
		{
			return;
		}
		registered = true;
		if ( const auto key = systems::event_key::make( "mapname" ) )
		{
			map_key = *key;
			( void )register_one( "game_newmap", &map_loaded );
			( void )register_one( "server_spawn", &map_loaded );
			( void )register_one( "client_disconnect", &map_unloaded );
		}
		std::fprintf( stderr, "[velocity] native round_start listener registered at verified manager slot 4\n" );
	}
	bool set_player_name( const convar_ref& variable, const std::string& name )
	{
		const auto binding = runtime_engine.load( std::memory_order_acquire );
		if ( !binding || name.empty( ) || name.size( ) > 160 || name.find( '\0' ) != std::string::npos ||
			 variable.type != 9 )
		{
			return false;
		}
		const auto original_flags = variable.flags( );
		if ( !original_flags )
		{
			return false;
		}
		constexpr std::uint64_t protected_flag = 1u << 5, userinfo_flag = 1u << 9, registry_restricted_flag = 1u << 10;
		const auto flags = ( *original_flags | userinfo_flag ) & ~( protected_flag | registry_restricted_flag );
		if ( !variable.set_flags( flags ) )
		{
			return false;
		}
		const char* arguments[]{ "setinfo", "name", name.c_str( ) };
		struct native_command {
			std::array<std::byte, linux_event_data::command_argc_offset> storage{ };
			int count{ 3 };
			std::uint32_t padding{ };
			const char* const* arguments{ };
		} command;
		command.arguments = arguments;
		reinterpret_cast<void ( * )( void*, const native_command* )>( binding->set_info )(
			nullptr, &command );
		if ( variable.flags( ) == flags )
		{
			( void )variable.set_flags( *original_flags );
		}
		return true;
	}
	bool execute_server_command( const std::string& command )
	{
		const auto binding = runtime_engine.load( std::memory_order_acquire );
		if ( !binding || command.empty( ) || command.size( ) > 4096 || command.find( '\0' ) != std::string::npos )
		{
			return false;
		}
		const auto engine = binding->object;
		const auto table = binding->table;
		const auto fn = binding->command;
		if ( memory::safe_read<std::uintptr_t>( engine ) != table ||
			 memory::safe_read<std::uintptr_t>( table + linux_event_data::server_command_slot * 8 ) != fn )
		{
			return false;
		}
		reinterpret_cast<void ( * )( std::uintptr_t, int, const char* )>( fn )( engine, 0, command.c_str( ) );
		return true;
	}
} // namespace velocity::game
