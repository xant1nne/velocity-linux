
// ================================================================================
// +------------------------------------------------+
// | TG Bot: @imguisource_bot                       |
// | ImGui Source: @ImGui_Source_FIXNEY                        |
// | shit src 🧨: @il2cpp_src                        |
// +------------------------------------------------+
// ================================================================================

#include <utilities/hooking/vtable.hpp>
#include <utilities/memory/memory.hpp>
#include <atomic>
#include <cstdio>
#include <sys/mman.h>
#include <unistd.h>
namespace hooking {
	namespace {
		bool writable( std::uintptr_t address )
		{
			FILE* file = fopen( "/proc/self/maps", "r" );
			if ( !file )
			{
				return false;
			}
			char line[ 512 ];
			bool found = false;
			while ( fgets( line, sizeof( line ), file ) )
			{
				unsigned long begin = 0, end = 0;
				char flags[ 5 ]{ };
				if ( sscanf( line, "%lx-%lx %4s", &begin, &end, flags ) == 3 && flags[ 1 ] == 'w' && address >= begin &&
					 address < end && end - address >= sizeof( std::uintptr_t ) )
				{
					found = true;
					break;
				}
			}
			fclose( file );
			return found;
		}
	} // namespace

	vtable::~vtable( )
	{
		( void )reset( );
	}
	bool vtable::attach( std::uintptr_t object, std::size_t slots )
	{
		if ( active( ) || !object || object % alignof( std::uintptr_t ) || !slots || slots > 1024 )
		{
			return false;
		}
		auto original = memory::safe_read<std::uintptr_t>( object );
		if ( !original || *original < 16 )
		{
			return false;
		}
		auto page = sysconf( _SC_PAGESIZE );
		if ( page <= 0 )
		{
			return false;
		}
		auto bytes = ( slots + 2 ) * sizeof( std::uintptr_t );
		auto mapped = ( bytes + page - 1 ) / page * page;
		auto* region = mmap( nullptr, mapped, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
		if ( region == MAP_FAILED )
		{
			return false;
		}
		if ( !memory::copy_read( *original - 16, region, bytes ) || mprotect( region, mapped, PROT_READ ) != 0 )
		{
			munmap( region, mapped );
			return false;
		}
		auto table = reinterpret_cast<std::uintptr_t>( region ) + 16;

		if ( !writable( object ) )
		{
			munmap( region, mapped );
			return false;
		}
		auto expected = *original;
		if ( !std::atomic_ref<std::uintptr_t>( *reinterpret_cast<std::uintptr_t*>( object ) )
				  .compare_exchange_strong( expected, table, std::memory_order_acq_rel ) )
		{
			munmap( region, mapped );
			return false;
		}
		m_object = object;
		m_original = *original;
		m_table = table;
		m_mapping = region;
		m_slots = slots;
		m_bytes = mapped;
		return true;
	}
	bool vtable::replace( std::size_t slot, std::uintptr_t function )
	{
		if ( !active( ) || slot >= m_slots || !function )
		{
			return false;
		}
		bool code = false;
		for ( const auto& m : memory::loaded_modules( ) )
		{
			for ( const auto& s : m.segments )
			{
				if ( s.executable && function >= s.begin && function < s.end )
				{
					code = true;
				}
			}
		}

		if ( !code )
		{
			FILE* file = fopen( "/proc/self/maps", "r" );
			if ( !file )
			{
				return false;
			}
			char line[ 512 ];
			while ( fgets( line, sizeof( line ), file ) )
			{
				unsigned long begin = 0, end = 0;
				char flags[ 5 ]{ };
				if ( sscanf( line, "%lx-%lx %4s", &begin, &end, flags ) == 3 && flags[ 2 ] == 'x' &&
					 function >= begin && function < end )
				{
					code = true;
					break;
				}
			}
			fclose( file );
		}
		if ( !code || mprotect( m_mapping, m_bytes, PROT_READ | PROT_WRITE ) != 0 )
		{
			return false;
		}
		auto* entries = reinterpret_cast<std::uintptr_t*>( m_table );
		std::atomic_ref<std::uintptr_t>( entries[ slot ] ).store( function, std::memory_order_release );
		return mprotect( m_mapping, m_bytes, PROT_READ ) == 0;
	}
	std::uintptr_t vtable::original( std::size_t slot ) const
	{
		if ( !active( ) || slot >= m_slots )
		{
			return 0;
		}
		return memory::safe_read<std::uintptr_t>( m_original + slot * sizeof( std::uintptr_t ) ).value_or( 0 );
	}
	bool vtable::reset( )
	{
		if ( !active( ) )
		{
			return true;
		}
		auto current = memory::safe_read<std::uintptr_t>( m_object );
		if ( !current || *current != m_table )
		{
			return false;
		}
		if ( !writable( m_object ) )
		{
			return false;
		}
		auto expected = m_table;
		if ( !std::atomic_ref<std::uintptr_t>( *reinterpret_cast<std::uintptr_t*>( m_object ) )
				  .compare_exchange_strong( expected, m_original, std::memory_order_acq_rel ) )
		{
			return false;
		}
		munmap( m_mapping, m_bytes );
		m_object = m_original = m_table = 0;
		m_mapping = nullptr;
		m_slots = m_bytes = 0;
		return true;
	}
} // namespace hooking
