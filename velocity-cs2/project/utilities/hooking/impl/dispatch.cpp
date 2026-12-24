
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#include <utilities/hooking/dispatch.hpp>
#include <cstdio>
#include <dlfcn.h>
#include <limits>
#include <sys/mman.h>
#include <unistd.h>
namespace hooking {
	namespace {
		bool permission( std::uintptr_t address, std::size_t length, char needed, int index )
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
				if ( sscanf( line, "%lx-%lx %4s", &begin, &end, flags ) == 3 && flags[ index ] == needed &&
					 address >= begin && address < end && length <= end - address )
				{
					found = true;
					break;
				}
			}
			fclose( file );
			return found;
		}
	} // namespace
	dispatch::~dispatch( )
	{
		( void )reset( );
	}
	bool dispatch::install( const memory::module& owner, std::uintptr_t rva, std::uintptr_t replacement )
	{
		if ( active( ) || rva > std::numeric_limits<std::uintptr_t>::max( ) - owner.base )
		{
			return false;
		}
		const auto slot = owner.base + rva;
		if ( slot % alignof( std::uintptr_t ) || !permission( slot, 8, 'w', 1 ) ||
			 !permission( replacement, 1, 'x', 2 ) )
		{
			return false;
		}
		auto* hold = dlopen( owner.path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
		if ( !hold )
		{
			return false;
		}
		const auto held = memory::find_module( owner.path );
		if ( !held || held->base != owner.base || held->build_id != owner.build_id )
		{
			dlclose( hold );
			return false;
		}
		const auto previous = memory::safe_read<std::uintptr_t>( slot );
		bool owned_code = false;
		if ( previous )
		{
			for ( const auto& s : owner.segments )
			{
				if ( s.executable && *previous >= s.begin && *previous < s.end )
				{
					owned_code = true;
				}
			}
		}
		if ( !previous || !owned_code || *previous == replacement )
		{
			dlclose( hold );
			return false;
		}
		dlclose( hold );
		return install_external( owner, rva, *previous, replacement );
	}
	bool dispatch::install_external( const memory::module& owner, std::uintptr_t rva, std::uintptr_t previous,
									 std::uintptr_t replacement )
	{
		if ( active( ) || rva > std::numeric_limits<std::uintptr_t>::max( ) - owner.base )
		{
			return false;
		}
		const auto slot = owner.base + rva;
		bool owned_slot = false;
		for ( const auto& s : owner.segments )
		{
			if ( s.writable && slot >= s.begin && slot + 8 <= s.end )
			{
				owned_slot = true;
			}
		}
		if ( !owned_slot || slot % alignof( std::uintptr_t ) || !permission( slot, 8, 'w', 1 ) ||
			 !permission( previous, 1, 'x', 2 ) || !permission( replacement, 1, 'x', 2 ) || previous == replacement )
		{
			return false;
		}
		auto* hold = dlopen( owner.path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
		if ( !hold )
		{
			return false;
		}
		const auto held = memory::find_module( owner.path );
		if ( !held || held->base != owner.base || held->build_id != owner.build_id )
		{
			dlclose( hold );
			return false;
		}
		original_.store( previous, std::memory_order_release );
		auto expected = previous;
		if ( !std::atomic_ref<std::uintptr_t>( *reinterpret_cast<std::uintptr_t*>( slot ) )
				  .compare_exchange_strong( expected, replacement, std::memory_order_acq_rel ) )
		{
			original_.store( 0, std::memory_order_release );
			dlclose( hold );
			return false;
		}
		slot_ = slot;
		replacement_ = replacement;
		hold_ = hold;
		return true;
	}
	bool dispatch::install_readonly( const memory::module& owner, std::uintptr_t rva, std::uintptr_t previous,
									 std::uintptr_t replacement )
	{
		if ( active( ) || readonly_page_ || rva > std::numeric_limits<std::uintptr_t>::max( ) - owner.base )
		{
			return false;
		}
		const auto slot = owner.base + rva;
		const auto page = sysconf( _SC_PAGESIZE );
		if ( page <= 0 )
		{
			return false;
		}
		bool owned = false;
		for ( const auto& s : owner.segments )
		{
			if ( s.executable && previous >= s.begin && previous < s.end )
			{
				owned = true;
			}
		}
		if ( !owned || slot % alignof( std::uintptr_t ) || !permission( slot, 8, 'r', 0 ) ||
			 permission( slot, 8, 'w', 1 ) || permission( slot, 8, 'x', 2 ) )
		{
			return false;
		}
		bool data = false;
		for ( const auto& s : owner.segments )
		{
			if ( s.readable && s.writable && !s.executable && slot >= s.begin && slot < s.end && 8 <= s.end - slot )
			{
				data = true;
			}
		}
		if ( !data )
		{
			return false;
		}
		auto* retained = dlopen( owner.path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
		if ( !retained )
		{
			return false;
		}
		const auto held = memory::find_module( owner.path );
		if ( !held || held->base != owner.base || held->build_id != owner.build_id )
		{
			dlclose( retained );
			return false;
		}

		readonly_page_ = slot / std::size_t( page ) * std::size_t( page );
		readonly_size_ = std::size_t( page );
		if ( mprotect( reinterpret_cast<void*>( readonly_page_ ), readonly_size_, PROT_READ | PROT_WRITE ) )
		{
			readonly_page_ = readonly_size_ = 0;
			dlclose( retained );
			return false;
		}
		const auto installed = install_external( owner, rva, previous, replacement );
		const bool restored = mprotect( reinterpret_cast<void*>( readonly_page_ ), readonly_size_, PROT_READ ) == 0;
		if ( !installed && restored )
		{
			readonly_page_ = readonly_size_ = 0;
		}
		if ( !installed && !restored )
		{
			hold_ = retained;
		}
		else
		{
			dlclose( retained );
		}
		return installed && restored;
	}
	bool dispatch::reset( )
	{
		if ( !active( ) )
		{
			if ( readonly_page_ )
			{
				if ( mprotect( reinterpret_cast<void*>( readonly_page_ ), readonly_size_, PROT_READ ) )
				{
					return false;
				}
				readonly_page_ = readonly_size_ = 0;
			}
			if ( hold_ )
			{
				dlclose( hold_ );
				hold_ = nullptr;
			}
			return true;
		}
		if ( readonly_page_ &&
			 mprotect( reinterpret_cast<void*>( readonly_page_ ), readonly_size_, PROT_READ | PROT_WRITE ) )
		{
			return false;
		}
		if ( !permission( slot_, 8, 'w', 1 ) )
		{
			if ( readonly_page_ )
			{
				( void )mprotect( reinterpret_cast<void*>( readonly_page_ ), readonly_size_, PROT_READ );
			}
			return false;
		}
		auto expected = replacement_;
		const bool changed = std::atomic_ref<std::uintptr_t>( *reinterpret_cast<std::uintptr_t*>( slot_ ) )
								 .compare_exchange_strong( expected, original( ), std::memory_order_acq_rel );
		const bool restored =
			!readonly_page_ || mprotect( reinterpret_cast<void*>( readonly_page_ ), readonly_size_, PROT_READ ) == 0;
		if ( !changed )
		{
			return false;
		}
		slot_ = replacement_ = 0;
		original_.store( 0, std::memory_order_release );
		if ( restored )
		{
			readonly_page_ = readonly_size_ = 0;
			dlclose( hold_ );
			hold_ = nullptr;
		}
		return restored;
	}
} // namespace hooking
