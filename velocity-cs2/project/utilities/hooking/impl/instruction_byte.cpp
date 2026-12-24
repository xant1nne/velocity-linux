
// ================================================================================
// Наш телеграм бот: t.me/imguisource_bot
// Наш канал ImGui Source: t.me/ImGui_Source_FIXNEY
// Второй канал shit src 🧨: t.me/il2cpp_src
// ================================================================================

#include <utilities/hooking/instruction_byte.hpp>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sys/mman.h>
#include <unistd.h>

namespace hooking {
	bool instruction_byte::bind( const memory::module& owner, std::uintptr_t rva,
								 std::span<const std::uint8_t> signature, std::size_t immediate,
								 std::uint8_t replacement )
	{
		if ( bound( ) || signature.empty( ) || signature.size( ) > signature_.size( ) ||
			 immediate >= signature.size( ) || signature[ immediate ] == replacement ||
			 rva > std::numeric_limits<std::uintptr_t>::max( ) - owner.base )
		{
			return false;
		}
		const auto address = owner.base + rva;
		bool executable = false;
		for ( const auto& s : owner.segments )
		{
			if ( s.readable && s.executable && !s.writable && address >= s.begin && address < s.end &&
				 signature.size( ) <= s.end - address )
			{
				executable = true;
			}
		}
		if ( !executable )
		{
			return false;
		}

		auto* maps = std::fopen( "/proc/self/maps", "r" );
		if ( !maps )
		{
			return false;
		}
		char line[ 512 ];
		bool rx = false;
		while ( std::fgets( line, sizeof( line ), maps ) )
		{
			unsigned long first{ }, last{ };
			char flags[ 5 ]{ };
			if ( std::sscanf( line, "%lx-%lx %4s", &first, &last, flags ) == 3 && address >= first && address < last &&
				 signature.size( ) <= last - address )
			{
				rx = flags[ 0 ] == 'r' && flags[ 1 ] == '-' && flags[ 2 ] == 'x';
				break;
			}
		}
		std::fclose( maps );
		if ( !rx )
		{
			return false;
		}
		std::array<std::uint8_t, 16> actual{ };
		if ( !memory::copy_read( address, actual.data( ), signature.size( ) ) ||
			 std::memcmp( actual.data( ), signature.data( ), signature.size( ) ) )
		{
			return false;
		}
		const auto page_size = sysconf( _SC_PAGESIZE );
		if ( page_size <= 0 )
		{
			return false;
		}
		address_ = address;
		length_ = signature.size( );
		immediate_ = immediate;
		replacement_ = replacement;
		std::memcpy( signature_.data( ), signature.data( ), length_ );
		page_size_ = std::size_t( page_size );
		page_ = ( address_ + immediate_ ) / page_size_ * page_size_;
		return true;
	}
	bool instruction_byte::set_enabled( bool enabled )
	{
		if ( !bound( ) )
		{
			return false;
		}
		if ( writable_ )
		{
			if ( mprotect( reinterpret_cast<void*>( page_ ), page_size_, PROT_READ | PROT_EXEC ) != 0 )
			{
				return false;
			}
			writable_ = false;
		}
		if ( enabled == enabled_ )
		{
			return true;
		}
		std::array<std::uint8_t, 16> actual{ };
		if ( !memory::copy_read( address_, actual.data( ), length_ ) )
		{
			return false;
		}
		const auto expected = enabled_ ? replacement_ : signature_[ immediate_ ];
		for ( std::size_t i = 0; i < length_; ++i )
		{
			if ( actual[ i ] != ( i == immediate_ ? expected : signature_[ i ] ) )
			{
				return false;
			}
		}
		if ( mprotect( reinterpret_cast<void*>( page_ ), page_size_, PROT_READ | PROT_WRITE | PROT_EXEC ) != 0 )
		{
			return false;
		}
		writable_ = true;

		auto value = expected;
		static_assert( std::atomic_ref<std::uint8_t>::is_always_lock_free );
		const bool changed = std::atomic_ref<std::uint8_t>( *reinterpret_cast<std::uint8_t*>( address_ + immediate_ ) )
								 .compare_exchange_strong( value, enabled ? replacement_ : signature_[ immediate_ ],
														   std::memory_order_acq_rel );
		if ( changed )
		{
			enabled_ = enabled;
			__builtin___clear_cache( reinterpret_cast<char*>( address_ ),
									 reinterpret_cast<char*>( address_ + length_ ) );
		}
		const bool restored = mprotect( reinterpret_cast<void*>( page_ ), page_size_, PROT_READ | PROT_EXEC ) == 0;
		writable_ = !restored;
		return changed && restored;
	}
} // namespace hooking
