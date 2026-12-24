
// ================================================================================
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// Telegram Bot: t.me/imguisource_bot
// ImGui Source: t.me/ImGui_Source_FIXNEY
// shit src 🧨: t.me/il2cpp_src
// ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
// ================================================================================

#include <core/systems/interfaces.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <dlfcn.h>
#include <limits>
#include <memory>
namespace velocity::game {
	namespace {
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code = false )
		{
			if ( size > std::numeric_limits<std::uintptr_t>::max( ) - address )
			{
				return false;
			}
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& s ) {
				return s.readable && ( !code || s.executable ) && address >= s.begin && address + size <= s.end;
			} );
		}
		bool mapped( const std::vector<memory::module>& modules, std::uintptr_t address, std::size_t size,
					 bool code = false )
		{
			return std::any_of( modules.begin( ), modules.end( ),
								[ & ]( const auto& m ) { return contains( m, address, size, code ); } );
		}
	} // namespace
	const char* state_name( interface_state state ) noexcept
	{
		switch ( state )
		{
		case interface_state::module_missing:
			return "module missing";
		case interface_state::build_mismatch:
			return "build ID mismatch";
		case interface_state::pending:
			return "not initialized";
		case interface_state::invalid:
			return "invalid registration or vtable";
		case interface_state::available:
			return "available";
		}
		return "unknown";
	}
	std::vector<interface_result> inspect_interfaces( std::span<const linux_interface_data::binding> bindings )
	{
		const auto modules = memory::loaded_modules( );
		std::vector<interface_result> results;
		results.reserve( bindings.size( ) );
		for ( const auto& binding : bindings )
		{
			auto& result = results.emplace_back( );
			result.module = binding.module;
			result.name = binding.name;
			const auto module = std::find_if( modules.begin( ), modules.end( ), [ & ]( const auto& m ) {
				return m.name == binding.module || m.path == binding.module;
			} );
			if ( module == modules.end( ) )
			{
				continue;
			}
			if ( binding.build_id.empty( ) || module->build_id != binding.build_id )
			{
				result.state = interface_state::build_mismatch;
				continue;
			}

			auto* hold = dlopen( module->path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
			if ( !hold )
			{
				continue;
			}
			struct close_handle {
				void* handle;
				~close_handle( )
				{
					dlclose( handle );
				}
			} close{ hold };
			const auto held_module = memory::find_module( module->path );
			if ( !held_module || held_module->base != module->base || held_module->build_id != binding.build_id )
			{
				result.state = interface_state::build_mismatch;
				continue;
			}
			result.state = interface_state::invalid;
			const auto maximum = std::numeric_limits<std::uintptr_t>::max( ) - module->base;
			if ( binding.registration_rva > maximum || binding.factory_rva > maximum ||
				 binding.singleton_rva > maximum )
			{
				continue;
			}
			const auto registration = module->base + binding.registration_rva;
			const auto factory = module->base + binding.factory_rva;
			const auto object = module->base + binding.singleton_rva;
			if ( !contains( *module, registration, 24 ) || !contains( *module, factory, 8, true ) ||
				 !contains( *module, object, 8 ) )
			{
				continue;
			}
			auto fields = memory::safe_read<std::array<std::uintptr_t, 3>>( registration );
			if ( !fields )
			{
				continue;
			}
			if ( ( *fields )[ 0 ] == 0 && ( *fields )[ 1 ] == 0 )
			{
				result.state = interface_state::pending;
				continue;
			}
			if ( ( *fields )[ 0 ] != factory || !contains( *module, ( *fields )[ 1 ], binding.name.size( ) + 1 ) )
			{
				continue;
			}
			std::string name( binding.name.size( ) + 1, '\0' );
			if ( !memory::copy_read( ( *fields )[ 1 ], name.data( ), name.size( ) ) || name.back( ) != 0 ||
				 std::string_view( name.data( ), name.size( ) - 1 ) != binding.name )
			{
				continue;
			}

			std::array<unsigned char, 8> code{ };
			if ( !memory::copy_read( factory, code.data( ), code.size( ) ) )
			{
				continue;
			}
			if ( code[ 0 ] != 0x48 || code[ 1 ] != 0x8d || code[ 2 ] != 0x05 || code[ 7 ] != 0xc3 )
			{
				continue;
			}
			std::int32_t relative{ };
			std::memcpy( &relative, code.data( ) + 3, 4 );
			if ( factory > std::numeric_limits<std::uintptr_t>::max( ) - 7 )
			{
				continue;
			}
			const auto next = factory + 7;
			if ( relative < 0 && std::uint64_t( -std::int64_t( relative ) ) > next )
			{
				continue;
			}
			if ( relative >= 0 && std::uint64_t( relative ) > std::numeric_limits<std::uintptr_t>::max( ) - next )
			{
				continue;
			}
			if ( next + relative != object )
			{
				continue;
			}
			const auto table = memory::safe_read<std::uintptr_t>( object ).value_or( 0 );
			if ( !table )
			{
				result.state = interface_state::pending;
				continue;
			}
			if ( table < 16 || !mapped( modules, table - 16, 24 ) )
			{
				continue;
			}
			const auto header = memory::safe_read<std::array<std::uintptr_t, 3>>( table - 16 );
			if ( !header || ( *header )[ 0 ] != 0 || !mapped( modules, ( *header )[ 1 ], 16 ) ||
				 !mapped( modules, ( *header )[ 2 ], 1, true ) )
			{
				continue;
			}
			result.object = object;
			result.vtable = table;
			result.state = interface_state::available;
		}
		return results;
	}
	std::vector<interface_result> inspect_services( std::span<const linux_interface_data::service_binding> bindings )
	{
		const auto modules = memory::loaded_modules( );
		std::vector<interface_result> results;
		results.reserve( bindings.size( ) );
		for ( const auto& binding : bindings )
		{
			auto& result = results.emplace_back( );
			result.module = binding.module;
			result.name = binding.name;
			const auto module = std::find_if( modules.begin( ), modules.end( ), [ & ]( const auto& m ) {
				return m.name == binding.module || m.path == binding.module;
			} );
			if ( module == modules.end( ) )
			{
				continue;
			}
			if ( binding.build_id.empty( ) || module->build_id != binding.build_id )
			{
				result.state = interface_state::build_mismatch;
				continue;
			}
			auto* hold = dlopen( module->path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
			if ( !hold )
			{
				continue;
			}
			struct close_handle {
				void* handle;
				~close_handle( )
				{
					dlclose( handle );
				}
			} close{ hold };
			const auto held_module = memory::find_module( module->path );
			if ( !held_module || held_module->base != module->base || held_module->build_id != binding.build_id )
			{
				result.state = interface_state::build_mismatch;
				continue;
			}
			result.state = interface_state::invalid;
			const auto maximum = std::numeric_limits<std::uintptr_t>::max( ) - module->base;
			if ( binding.reference_rva > maximum || binding.storage_rva > maximum || binding.vtable_rva > maximum )
			{
				continue;
			}
			const auto reference = module->base + binding.reference_rva;
			const auto storage = module->base + binding.storage_rva;
			const auto table = module->base + binding.vtable_rva;
			if ( !contains( *module, reference, 16 ) || !contains( *module, storage, 8 ) || table < 16 ||
				 !contains( *module, table - 16, 24 ) )
			{
				continue;
			}
			const auto fields = memory::safe_read<std::array<std::uintptr_t, 2>>( reference );
			if ( !fields || ( *fields )[ 1 ] != storage ||
				 !contains( *module, ( *fields )[ 0 ], binding.name.size( ) + 1 ) )
			{
				continue;
			}
			std::string name( binding.name.size( ) + 1, '\0' );
			if ( !memory::copy_read( ( *fields )[ 0 ], name.data( ), name.size( ) ) || name.back( ) != 0 ||
				 std::string_view( name.data( ), name.size( ) - 1 ) != binding.name )
			{
				continue;
			}
			const auto object = memory::safe_read<std::uintptr_t>( storage ).value_or( 0 );
			if ( !object )
			{
				result.state = interface_state::pending;
				continue;
			}
			const auto live_table = memory::safe_read<std::uintptr_t>( object );
			if ( !live_table || *live_table != table )
			{
				continue;
			}
			const auto header = memory::safe_read<std::array<std::uintptr_t, 3>>( table - 16 );
			if ( !header || ( *header )[ 0 ] != 0 || !mapped( modules, ( *header )[ 1 ], 16 ) ||
				 !mapped( modules, ( *header )[ 2 ], 1, true ) )
			{
				continue;
			}
			result.object = object;
			result.vtable = table;
			result.state = interface_state::available;
		}
		return results;
	}
	std::vector<interface_result> inspect_native_interfaces( std::span<const linux_interface_data::binding> bindings )
	{
		const auto modules = memory::loaded_modules( );
		std::vector<interface_result> results;
		results.reserve( bindings.size( ) );
		for ( const auto& binding : bindings )
		{
			auto& result = results.emplace_back( );
			result.module = binding.module;
			result.name = binding.name;
			const auto module = std::find_if( modules.begin( ), modules.end( ), [ & ]( const auto& m ) { return m.name == binding.module || m.path == binding.module; } );
			if ( module == modules.end( ) ) continue;
			result.state = interface_state::invalid;
			if ( binding.name.empty( ) || binding.name.find( '\0' ) != binding.name.npos ) continue;
			auto* hold = dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
			if ( !hold ) continue;
			const std::unique_ptr<void, int ( * )( void* )> retained( hold, &dlclose );
			const auto factory = memory::get_module_export( module->name + ":CreateInterface" );
			if ( !contains( *module, factory, 1, true ) ) continue;
			int status = -1;
			const auto object = reinterpret_cast<std::uintptr_t>( reinterpret_cast<void* ( * )( const char*, int* )>( factory )( result.name.c_str( ), &status ) );
			if ( status != 0 || !object ) continue;
			const auto table = memory::safe_read<std::uintptr_t>( object ).value_or( 0 );
			if ( table < 16 || !mapped( modules, table - 16, 24 ) ) continue;
			const auto header = memory::safe_read<std::array<std::uintptr_t, 3>>( table - 16 );
			if ( !header || ( *header )[ 0 ] != 0 || !mapped( modules, ( *header )[ 1 ], 16 ) || !mapped( modules, ( *header )[ 2 ], 1, true ) ) continue;
			result.object = object;
			result.vtable = table;
			result.state = interface_state::available;
		}
		return results;
	}
	void poll_interfaces( )
	{

		static bool complete = false;
		if ( complete )
		{
			return;
		}
		static auto next = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < next )
		{
			return;
		}
		next = now + std::chrono::seconds( 1 );
		if ( !memory::find_module( "libclient.so" ) )
		{
			return;
		}
		static std::vector<std::pair<std::string, interface_state>> previous;
		auto results = inspect_native_interfaces( );
		const auto services = inspect_services( );
		results.insert( results.end( ), services.begin( ), services.end( ) );
		std::vector<std::pair<std::string, interface_state>> current;
		for ( const auto& result : results )
		{
			current.emplace_back( result.module + ":" + result.name, result.state );
		}
		if ( current == previous )
		{
			return;
		}
		previous = std::move( current );
		std::size_t count = 0;
		for ( const auto& result : results )
		{
			count += result.state == interface_state::available;
			std::fprintf( stderr, "[velocity] interface %s:%s: %s\n", result.module.c_str( ),
						  result.name.c_str( ), state_name( result.state ) );
		}
		std::fprintf( stderr,
					  "[velocity] %zu/%zu catalog interfaces available; game features use SDL callbacks\n", count,
					  results.size( ) );
		complete = count == results.size( );
	}
} // namespace velocity::game
