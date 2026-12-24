
// ================================================================================
// Проверенные сурсы в боте @imguisource_bot
// Официальный канал: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй канал: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <utilities/hooking/relative_call.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <limits>
#include <sys/mman.h>
#include <unistd.h>
#include <cpuid.h>
namespace hooking {
	namespace {
		bool compare_displacement( std::uintptr_t address, std::int32_t expected, std::int32_t desired )
		{
			bool changed;
			asm volatile( "lock cmpxchgl %[desired], (%[address])"
				: "=@ccz"( changed ), "+a"( expected )
				: [address] "r"( address ), [desired] "r"( desired ) : "memory", "cc" );
			return changed;
		}
		bool single_cache_line( std::uintptr_t address, std::size_t size )
		{
			unsigned a{ }, b{ }, c{ }, d{ };
			if ( !__get_cpuid( 1, &a, &b, &c, &d ) ) return false;
			const auto line = ( ( b >> 8 ) & 255 ) * 8;
			return line >= 16 && address / line == ( address + size - 1 ) / line;
		}
		bool cx16_available( )
		{
			unsigned a{ }, b{ }, c{ }, d{ };
			return __get_cpuid( 1, &a, &b, &c, &d ) && ( c & ( 1u << 13 ) );
		}
		bool compare_word( std::uintptr_t address, std::array<std::uint64_t, 2> expected,
						   const std::array<std::uint64_t, 2>& desired )
		{
			bool changed;

			asm volatile( "lock cmpxchg16b (%[address])"
						  : "=@ccz"( changed ), "+a"( expected[0] ), "+d"( expected[1] )
						  : [address] "r"( address ), "b"( desired[0] ), "c"( desired[1] )
						  : "memory", "cc" );
			return changed;
		}
		struct mapping {
			std::uintptr_t begin, end;
			char access[ 5 ];
		};
		std::vector<mapping> mappings( )
		{
			std::vector<mapping> result;
			auto* f = std::fopen( "/proc/self/maps", "r" );
			if ( !f )
			{
				return result;
			}
			char line[ 1024 ];
			while ( std::fgets( line, sizeof( line ), f ) )
			{
				mapping m{ };
				unsigned long a{ }, b{ };
				if ( std::sscanf( line, "%lx-%lx %4s", &a, &b, m.access ) == 3 )
				{
					m.begin = a;
					m.end = b;
					result.push_back( m );
				}
			}
			std::fclose( f );
			return result;
		}
		bool permission( const std::vector<mapping>& maps, std::uintptr_t a, std::size_t size, bool rx )
		{
			for ( const auto& m : maps )
			{
				if ( a >= m.begin && a < m.end && size <= m.end - a )
				{
					return m.access[ 0 ] == 'r' && m.access[ 2 ] == 'x' && ( !rx || m.access[ 1 ] == '-' );
				}
			}
			return false;
		}
		void* near_bridge( const std::vector<mapping>& maps, std::uintptr_t next, std::size_t page )
		{

			const auto range = std::uintptr_t( std::numeric_limits<std::int32_t>::max( ) );
			const auto lower = std::max<std::uintptr_t>( page, next > range ? next - range : page );
			const auto upper = next < std::numeric_limits<std::uintptr_t>::max( ) - range
								   ? next + range
								   : std::numeric_limits<std::uintptr_t>::max( ) - page;
			std::vector<std::uintptr_t> candidates;
			auto first = lower;
			for ( const auto& m : maps )
			{
				if ( m.end <= lower )
				{
					continue;
				}
				if ( m.begin > upper )
				{
					break;
				}
				const auto end = std::min( m.begin, upper );
				const auto begin = ( first + page - 1 ) / page * page;
				if ( end >= page && begin <= end - page )
				{
					const auto desired = next / page * page;
					candidates.push_back( std::clamp( desired, begin, ( end - page ) / page * page ) );
				}
				first = std::max( first, m.end );
			}
			if ( first <= upper - page )
			{
				const auto begin = ( first + page - 1 ) / page * page;
				if ( begin <= upper - page )
				{
					candidates.push_back( std::clamp( next / page * page, begin, ( upper - page ) / page * page ) );
				}
			}
			std::sort( candidates.begin( ), candidates.end( ), [ & ]( auto a, auto b ) {
				auto distance = [ & ]( auto v ) { return v > next ? v - next : next - v; };
				return distance( a ) < distance( b );
			} );
			for ( auto a : candidates )
			{
				auto* p = mmap( reinterpret_cast<void*>( a ), page, PROT_READ | PROT_WRITE,
								MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0 );
				if ( p != MAP_FAILED )
				{
					return p;
				}
			}
			return nullptr;
		}
	} // namespace
	relative_call::~relative_call( )
	{
		if ( bound( ) && !restore( ) )
		{
			return;
		}
		if ( bridge_ )
		{
			munmap( bridge_, page_size_ );
		}
		if ( hold_ )
		{
			dlclose( hold_ );
		}
	}
	bool relative_call::bind( const memory::module& owner, std::uintptr_t rva, std::uintptr_t target,
							  std::uintptr_t replacement )
	{
		if ( bound( ) || rva > std::numeric_limits<std::uintptr_t>::max( ) - owner.base )
		{
			return false;
		}
		const auto a = owner.base + rva;
		if ( a > std::numeric_limits<std::uintptr_t>::max( ) - 5 )
		{
			return false;
		}
		const bool unaligned = ( a + 1 ) % alignof( std::int32_t ) != 0;
		const bool locked_operand = unaligned && a / 16 != ( a + 4 ) / 16;
		const bool wide = unaligned && !locked_operand;
		if ( ( wide && !cx16_available( ) ) || ( locked_operand && !single_cache_line( a, 5 ) ) )
		{
			return false;
		}
		bool site = false, callee = false;
		for ( const auto& s : owner.segments )
		{
			if ( s.readable && s.executable && !s.writable && a >= s.begin && a < s.end && 5 <= s.end - a )
			{
				site = true;
			}
			if ( s.executable && target >= s.begin && target < s.end )
			{
				callee = true;
			}
		}
		if ( !site || !callee )
		{
			return false;
		}
		const auto maps = mappings( );
		if ( !permission( maps, a, 5, true ) || !permission( maps, replacement, 1, false ) || target == replacement )
		{
			return false;
		}
		const auto op = memory::safe_read<std::uint8_t>( a );
		const auto displacement = memory::safe_read<std::int32_t>( a + 1 );
		if ( op != 0xe8 || !displacement || a + 5 + *displacement != target )
		{
			return false;
		}
		const auto page = sysconf( _SC_PAGESIZE );
		if ( page <= 0 || ( a + 1 ) / page != ( a + 4 ) / page )
		{
			return false;
		}
		const auto word_address = a / 16 * 16;
		const auto word = wide ? memory::safe_read<std::array<std::uint64_t, 2>>( word_address )
							   : std::optional<std::array<std::uint64_t, 2>>{ };
		if ( wide && ( !word || !permission( maps, word_address, 16, true ) ) )
		{
			return false;
		}
		auto* hold = dlopen( owner.path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
		if ( !hold )
		{
			return false;
		}
		const auto retained = memory::find_module( owner.path );
		if ( !retained || retained->base != owner.base || retained->build_id != owner.build_id )
		{
			dlclose( hold );
			return false;
		}
		auto* bridge = near_bridge( maps, a + 5, std::size_t( page ) );
		if ( !bridge )
		{
			dlclose( hold );
			return false;
		}

		std::array<std::uint8_t, 14> code{ 0xff, 0x25, 0, 0, 0, 0 };
		std::memcpy( code.data( ) + 6, &replacement, 8 );
		std::memcpy( bridge, code.data( ), code.size( ) );
		const auto delta = std::int64_t( reinterpret_cast<std::uintptr_t>( bridge ) ) - std::int64_t( a + 5 );
		if ( delta < std::numeric_limits<std::int32_t>::min( ) || delta > std::numeric_limits<std::int32_t>::max( ) ||
			 mprotect( bridge, page, PROT_READ | PROT_EXEC ) != 0 )
		{
			munmap( bridge, page );
			dlclose( hold );
			return false;
		}
		__builtin___clear_cache( static_cast<char*>( bridge ), static_cast<char*>( bridge ) + code.size( ) );
		address_ = a;
		original_ = target;
		before_ = *displacement;
		after_ = std::int32_t( delta );
		bridge_ = bridge;
		hold_ = hold;
		page_size_ = page;
		page_ = ( a + 1 ) / page * page;
		wide_ = wide;
		locked_operand_ = locked_operand;
		if ( wide )
		{
			word_address_ = word_address;
			before_word_ = *word;
			after_word_ = *word;
			std::memcpy( reinterpret_cast<std::byte*>( after_word_.data( ) ) + ( a + 1 - word_address ), &after_, 4 );
		}
		return true;
	}
	bool relative_call::set_enabled( bool enabled )
	{
		if ( !bound( ) )
		{
			return false;
		}
		if ( writable_ )
		{
			if ( mprotect( reinterpret_cast<void*>( page_ ), page_size_, PROT_READ | PROT_EXEC ) )
			{
				return false;
			}
			writable_ = false;
		}
		if ( enabled == enabled_ )
		{
			return true;
		}
		if ( memory::safe_read<std::uint8_t>( address_ ) != 0xe8 )
		{
			return false;
		}
		auto expected = enabled_ ? after_ : before_;
		if ( memory::safe_read<std::int32_t>( address_ + 1 ) != expected )
		{
			return false;
		}
		if ( mprotect( reinterpret_cast<void*>( page_ ), page_size_, PROT_READ | PROT_WRITE | PROT_EXEC ) )
		{
			return false;
		}
		writable_ = true;
		static_assert( std::atomic_ref<std::int32_t>::is_always_lock_free );
		const bool changed =
			locked_operand_ ? compare_displacement( address_ + 1, expected, enabled ? after_ : before_ ) :
			wide_ ? compare_word( word_address_, enabled_ ? after_word_ : before_word_,
								  enabled ? after_word_ : before_word_ )
				  : std::atomic_ref<std::int32_t>( *reinterpret_cast<std::int32_t*>( address_ + 1 ) )
						.compare_exchange_strong( expected, enabled ? after_ : before_, std::memory_order_acq_rel );
		if ( changed )
		{
			enabled_ = enabled;
			__builtin___clear_cache( reinterpret_cast<char*>( address_ ), reinterpret_cast<char*>( address_ + 5 ) );
		}
		const bool restored = mprotect( reinterpret_cast<void*>( page_ ), page_size_, PROT_READ | PROT_EXEC ) == 0;
		if ( restored )
		{
			writable_ = false;
		}
		return changed && restored;
	}
} // namespace hooking
