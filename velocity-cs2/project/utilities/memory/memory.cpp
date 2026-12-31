#include <utilities/memory/memory.hpp>
#include <utilities/debug_log.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <sys/uio.h>
#include <unistd.h>
#include <cxxabi.h>
namespace memory {
	namespace {
		struct loaded_handle {
			void* value{ };
			explicit loaded_handle( const std::string& path ) : value( dlopen( path.c_str( ), RTLD_NOLOAD | RTLD_NOW ) )
			{
			}
			~loaded_handle( )
			{
				if ( value )
				{
					dlclose( value );
				}
			}
			loaded_handle( const loaded_handle& ) = delete;
			loaded_handle& operator=( const loaded_handle& ) = delete;
		};
		std::string_view filename( std::string_view path )
		{
			auto p = path.find_last_of( '/' );
			return p == path.npos ? path : path.substr( p + 1 );
		}
		std::pair<std::string_view, std::string_view> split( std::string_view value )
		{
			auto p = value.find( ':' );
			return p == value.npos ? std::pair<std::string_view, std::string_view>{ { }, value }
								   : std::pair{ value.substr( 0, p ), value.substr( p + 1 ) };
		}
		std::optional<module> find_base( std::uintptr_t base )
		{
			for ( auto& m : loaded_modules( ) )
			{
				if ( m.base == base )
				{
					return m;
				}
			}
			return { };
		}
		std::uintptr_t symbol( const module& m, std::string_view name )
		{
			if ( name.empty( ) || name.find( '\0' ) != name.npos )
			{
				return 0;
			}
			loaded_handle h( m.path );
			if ( !h.value )
			{
				return 0;
			}
			auto result = reinterpret_cast<std::uintptr_t>( dlsym( h.value, std::string( name ).c_str( ) ) );

			if ( result && !std::any_of( m.segments.begin( ), m.segments.end( ),
										 [ & ]( const segment& s ) { return result >= s.begin && result < s.end; } ) )
			{
				return 0;
			}
			return result;
		}
		struct byte {
			unsigned char value{ };
			bool wildcard{ };
		};
		enum class operation {
			direct,
			call,
			rip,
			pointer
		};
		struct pattern {
			std::vector<byte> bytes;
			operation op{ operation::direct };
			std::size_t operand{ };
			std::int64_t offset{ };
			bool dereference{ };
		};
		int hex( char c )
		{
			if ( c >= '0' && c <= '9' )
			{
				return c - '0';
			}
			if ( c >= 'a' && c <= 'f' )
			{
				return c - 'a' + 10;
			}
			if ( c >= 'A' && c <= 'F' )
			{
				return c - 'A' + 10;
			}
			return -1;
		}
		std::optional<pattern> parse( std::string_view text )
		{
			pattern p;
			bool have_operation = false, have_offset = false;
			for ( std::size_t i = 0; i < text.size( ); )
			{
				auto c = text[ i ];
				if ( std::isspace( static_cast<unsigned char>( c ) ) )
				{
					i++;
					continue;
				}
				if ( c == '>' || c == '*' || c == '^' )
				{
					if ( have_operation )
					{
						return { };
					}
					have_operation = true;
					p.op = c == '>' ? operation::call : c == '*' ? operation::rip : operation::pointer;
					p.operand = p.bytes.size( );
					i++;
					continue;
				}
				if ( c == '~' )
				{
					if ( p.dereference )
					{
						return { };
					}
					p.dereference = true;
					i++;
					continue;
				}
				if ( c == '+' || c == '-' )
				{
					if ( have_offset )
					{
						return { };
					}
					have_offset = true;
					bool negative = c == '-';
					auto start = ++i;
					while ( i < text.size( ) && hex( text[ i ] ) >= 0 )
					{
						i++;
					}
					if ( i == start )
					{
						return { };
					}
					std::uint64_t value{ };
					auto [ end, error ] = std::from_chars( text.data( ) + start, text.data( ) + i, value, 16 );
					if ( error != std::errc{ } || value > std::uint64_t( std::numeric_limits<std::int64_t>::max( ) ) )
					{
						return { };
					}
					p.offset = negative ? -std::int64_t( value ) : std::int64_t( value );
					continue;
				}
				if ( c == '?' )
				{
					i++;
					if ( i < text.size( ) && text[ i ] == '?' )
					{
						i++;
					}
					p.bytes.push_back( { 0, true } );
				}
				else
				{
					if ( i + 1 >= text.size( ) )
					{
						return { };
					}
					auto hi = hex( text[ i ] ), lo = hex( text[ i + 1 ] );
					if ( hi < 0 || lo < 0 )
					{
						return { };
					}
					p.bytes.push_back( { static_cast<unsigned char>( ( hi << 4 ) | lo ), false } );
					i += 2;
				}
				if ( p.bytes.size( ) > 512 )
				{
					return { };
				}
			}
			if ( p.bytes.empty( ) ||
				 std::all_of( p.bytes.begin( ), p.bytes.end( ), []( const byte& b ) { return b.wildcard; } ) )
			{
				return { };
			}
			return p;
		}
		std::optional<std::size_t> locate( std::span<const std::byte> data, const pattern& p, bool& ambiguous )
		{
			ambiguous = false;
			if ( data.size( ) < p.bytes.size( ) )
			{
				return { };
			}
			auto anchor =
				std::find_if( p.bytes.begin( ), p.bytes.end( ), []( const byte& b ) { return !b.wildcard; } ) -
				p.bytes.begin( );
			std::optional<std::size_t> match;
			for ( std::size_t i = 0; i <= data.size( ) - p.bytes.size( ); i++ )
			{
				if ( std::to_integer<unsigned char>( data[ i + anchor ] ) != p.bytes[ anchor ].value )
				{
					continue;
				}
				bool equal = true;
				for ( std::size_t j = 0; j < p.bytes.size( ); j++ )
				{
					if ( !p.bytes[ j ].wildcard &&
						 std::to_integer<unsigned char>( data[ i + j ] ) != p.bytes[ j ].value )
					{
						equal = false;
						break;
					}
				}
				if ( equal )
				{
					if ( match )
					{
						ambiguous = true;
						return { };
					}
					match = i;
				}
			}
			return match;
		}
		std::optional<std::uintptr_t> add( std::uintptr_t base, std::int64_t offset )
		{
			if ( offset >= 0 )
			{
				if ( std::uint64_t( offset ) > std::numeric_limits<std::uintptr_t>::max( ) - base )
				{
					return { };
				}
				return base + offset;
			}
			auto amount = std::uint64_t( -( offset + 1 ) ) + 1;
			if ( amount > base )
			{
				return { };
			}
			return base - amount;
		}
		std::uintptr_t apply( std::span<const std::byte> data, const pattern& p, std::size_t match,
							  std::uintptr_t virtual_base )
		{
			if ( match > std::numeric_limits<std::uintptr_t>::max( ) - virtual_base )
			{
				return 0;
			}
			auto result = virtual_base + match;
			auto operand = match + p.operand;
			if ( p.op == operation::call )
			{
				if ( operand >= data.size( ) ||
					 ( data[ operand ] != std::byte{ 0xe8 } && data[ operand ] != std::byte{ 0xe9 } ) )
				{
					return 0;
				}
				operand++;
			}
			if ( p.op == operation::rip || p.op == operation::call )
			{
				if ( operand > data.size( ) || data.size( ) - operand < 4 )
				{
					return 0;
				}
				std::int32_t relative;
				std::memcpy( &relative, data.data( ) + operand, 4 );
				if ( operand + 4 > std::numeric_limits<std::uintptr_t>::max( ) - virtual_base )
				{
					return 0;
				}
				auto target = add( virtual_base + operand + 4, relative );
				if ( !target )
				{
					return 0;
				}
				result = *target;
			}
			else if ( p.op == operation::pointer )
			{
				if ( operand > data.size( ) || data.size( ) - operand < sizeof( std::uintptr_t ) )
				{
					return 0;
				}
				std::memcpy( &result, data.data( ) + operand, sizeof( result ) );
			}
			auto target = add( result, p.offset );
			if ( !target )
			{
				return 0;
			}
			result = *target;
			if ( p.dereference )
			{
				result = safe_read<std::uintptr_t>( result ).value_or( 0 );
			}
			return result;
		}
	} // namespace
	namespace {
		struct pinned_range {
			std::uintptr_t begin{ }, end{ };
		};
		struct pinned_table {
			std::vector<pinned_range> ranges;
		};
		std::atomic<const pinned_table*> pinned_readable{ nullptr };
		std::mutex pinned_mutex;
		std::chrono::steady_clock::time_point next_pinned_refresh{ };

		bool is_pinned_engine_module( std::string_view name ) noexcept
		{
			return name == "libclient.so" || name == "libengine2.so" || name == "libscenesystem.so" ||
				   name == "libtier0.so" || name == "libanimationsystem.so" || name == "libschemasystem.so" ||
				   name == "libmaterialsystem2.so" || name == "libmeshsystem.so" || name == "libparticles.so" ||
				   name == "libpanorama.so" || name == "libvphysics2.so" || name == "libnetworksystem.so" ||
				   name == "librendersystemvulkan.so" || name == "libworldrenderer.so" ||
				   name == "libresourcesystem.so" || name == "libinputsystem.so";
		}

		void refresh_pinned_readable( ) noexcept
		{
			const auto now = std::chrono::steady_clock::now( );
			std::unique_lock lock( pinned_mutex, std::try_to_lock );
			if ( !lock.owns_lock( ) || now < next_pinned_refresh ) return;
			next_pinned_refresh = now + std::chrono::seconds( 2 );
			try {
				auto* table = new pinned_table( );
				dl_iterate_phdr(
					[]( dl_phdr_info* info, std::size_t, void* user ) {
						if ( !info->dlpi_name || !*info->dlpi_name ) return 0;
						const auto mod_name = filename( info->dlpi_name );
						if ( !is_pinned_engine_module( mod_name ) ) return 0;
						auto& out = *static_cast<pinned_table*>( user );
						for ( std::uint16_t i = 0; i < info->dlpi_phnum; ++i )
						{
							const auto& p = info->dlpi_phdr[ i ];
							if ( p.p_type != PT_LOAD || !p.p_memsz || !( p.p_flags & PF_R ) ) continue;
							const auto begin = static_cast<std::uintptr_t>( info->dlpi_addr + p.p_vaddr );
							const auto end = begin + static_cast<std::uintptr_t>( p.p_memsz );
							if ( end > begin ) out.ranges.push_back( { begin, end } );
						}
						return 0;
					},
					table );
				std::sort( table->ranges.begin( ), table->ranges.end( ),
						   []( const pinned_range& a, const pinned_range& b ) { return a.begin < b.begin; } );
				// Merge adjacent/overlapping readable segments for faster binary search.
				std::size_t write = 0;
				for ( std::size_t i = 0; i < table->ranges.size( ); ++i )
				{
					if ( write > 0 && table->ranges[ i ].begin <= table->ranges[ write - 1 ].end )
					{
						table->ranges[ write - 1 ].end = std::max( table->ranges[ write - 1 ].end, table->ranges[ i ].end );
					}
					else
					{
						table->ranges[ write++ ] = table->ranges[ i ];
					}
				}
				table->ranges.resize( write );
				// Keep previous snapshot leaked-safe for lock-free concurrent readers
				// (refreshed at most a few times during initial module load).
				if ( const auto* prev = pinned_readable.load( std::memory_order_acquire );
					 !prev || prev->ranges.size( ) != table->ranges.size( ) ||
					 !std::equal( prev->ranges.begin( ), prev->ranges.end( ), table->ranges.begin( ),
								  []( const pinned_range& a, const pinned_range& b ) {
									  return a.begin == b.begin && a.end == b.end;
								  } ) )
				{
					pinned_readable.store( table, std::memory_order_release );
				}
				else
				{
					delete table;
				}
			} catch ( ... ) {
			}
		}

		bool in_pinned_readable( std::uintptr_t address, std::size_t size ) noexcept
		{
			const auto* table = pinned_readable.load( std::memory_order_acquire );
			if ( !table )
			{
				refresh_pinned_readable( );
				table = pinned_readable.load( std::memory_order_acquire );
				if ( !table ) return false;
			}
			const auto& ranges = table->ranges;
			if ( ranges.empty( ) ) return false;
			const auto end = address + size;
			// Upper-bound on begin to find the last segment with seg.begin <= address.
			auto it = std::upper_bound( ranges.begin( ), ranges.end( ), address,
										[]( std::uintptr_t addr, const pinned_range& r ) { return addr < r.begin; } );
			if ( it == ranges.begin( ) ) return false;
			--it;
			return address >= it->begin && end <= it->end;
		}
	} // namespace

	bool copy_read( std::uintptr_t address, void* destination, std::size_t size ) noexcept
	{
		if ( !size )
		{
			return true;
		}
		if ( !address || !destination || size > std::numeric_limits<std::uintptr_t>::max( ) - address )
		{
			return false;
		}
		if ( in_pinned_readable( address, size ) )
		{
			std::memcpy( destination, reinterpret_cast<const void*>( address ), size );
			return true;
		}
		static const pid_t self_pid = getpid( );
		iovec local{ destination, size }, remote{ reinterpret_cast<void*>( address ), size };
		return process_vm_readv( self_pid, &local, 1, &remote, 1, 0 ) == static_cast<ssize_t>( size );
	}
	bool copy_write( std::uintptr_t address, const void* source, std::size_t size ) noexcept
	{
		if ( !size )
		{
			return true;
		}
		if ( !address || !source || size > std::numeric_limits<std::uintptr_t>::max( ) - address )
		{
			return false;
		}
		static const pid_t self_pid = getpid( );
		iovec local{ const_cast<void*>( source ), size }, remote{ reinterpret_cast<void*>( address ), size };
		return process_vm_writev( self_pid, &local, 1, &remote, 1, 0 ) == static_cast<ssize_t>( size );
	}
	std::vector<module> loaded_modules( )
	{
		refresh_pinned_readable( );
		std::vector<module> result;
		dl_iterate_phdr(
			[]( dl_phdr_info* info, std::size_t, void* user ) {
				if ( !info->dlpi_name || !*info->dlpi_name )
				{
					return 0;
				}
				memory::module m;
				m.path = info->dlpi_name;
				m.name = filename( m.path );
				m.base = info->dlpi_addr;
				for ( std::uint16_t i = 0; i < info->dlpi_phnum; i++ )
				{
					const auto& p = info->dlpi_phdr[ i ];
					if ( p.p_type != PT_LOAD || !p.p_memsz )
					{
						continue;
					}
					auto start = std::uintptr_t( info->dlpi_addr ) + p.p_vaddr;
					if ( p.p_memsz > std::numeric_limits<std::uintptr_t>::max( ) - start )
					{
						continue;
					}
					m.segments.push_back( { start, start + p.p_memsz, bool( p.p_flags & PF_R ),
											bool( p.p_flags & PF_W ), bool( p.p_flags & PF_X ) } );
				}
				for ( std::uint16_t i = 0; i < info->dlpi_phnum; i++ )
				{
					const auto& p = info->dlpi_phdr[ i ];
					if ( p.p_type != PT_NOTE || p.p_memsz > 65536 )
					{
						continue;
					}
					auto pos = std::uintptr_t( info->dlpi_addr ) + p.p_vaddr, end = pos + p.p_memsz;
					while ( pos <= end && end - pos >= sizeof( Elf64_Nhdr ) )
					{
						auto note = safe_read<Elf64_Nhdr>( pos );
						if ( !note )
						{
							break;
						}
						pos += sizeof( Elf64_Nhdr );
						auto name_bytes = ( std::uint64_t( note->n_namesz ) + 3 ) & ~std::uint64_t{ 3 };
						auto value_bytes = ( std::uint64_t( note->n_descsz ) + 3 ) & ~std::uint64_t{ 3 };
						if ( name_bytes > end - pos || value_bytes > end - pos - name_bytes )
						{
							break;
						}
						std::array<char, 4> name{ };
						if ( note->n_namesz == 4 && copy_read( pos, name.data( ), 4 ) &&
							 std::memcmp( name.data( ), "GNU", 4 ) == 0 && note->n_type == NT_GNU_BUILD_ID &&
							 note->n_descsz <= 64 )
						{
							std::array<unsigned char, 64> value{ };
							if ( copy_read( pos + name_bytes, value.data( ), note->n_descsz ) )
							{
								static constexpr char hex[] = "0123456789abcdef";
								for ( std::uint32_t j = 0; j < note->n_descsz; j++ )
								{
									m.build_id += hex[ value[ j ] >> 4 ];
									m.build_id += hex[ value[ j ] & 15 ];
								}
							}
						}
						pos += name_bytes + value_bytes;
					}
				}
				if ( !m.segments.empty( ) )
				{
					static_cast<std::vector<module>*>( user )->push_back( std::move( m ) );
				}
				return 0;
			},
			&result );
		return result;
	}
	std::optional<module> find_module( std::string_view name )
	{
		const auto target = name;
		const bool full = target.find( '/' ) != target.npos;
		for ( auto& m : loaded_modules( ) )
		{
			if ( full ? m.path == target : m.name == target )
			{
				return m;
			}
		}
		return { };
	}
	std::uintptr_t get_module_base( std::string_view name )
	{
		auto m = find_module( name );
		return m ? m->base : 0;
	}
	std::uintptr_t get_module_size( std::uintptr_t base )
	{
		auto m = find_base( base );
		if ( !m )
		{
			return 0;
		}
		std::uintptr_t end = base;
		for ( auto& s : m->segments )
		{
			end = std::max( end, s.end );
		}
		return end - base;
	}
	std::uintptr_t get_module_export_with_base( std::uintptr_t base, std::string_view name )
	{
		auto m = find_base( base );
		return m ? symbol( *m, name ) : 0;
	}
	std::uintptr_t get_module_export( std::string_view name )
	{
		auto [ prefix, export_name ] = split( name );
		if ( !prefix.empty( ) )
		{
			auto m = find_module( prefix );
			return m ? symbol( *m, export_name ) : 0;
		}
		if ( export_name.empty( ) || export_name.find( '\0' ) != export_name.npos )
		{
			return 0;
		}
		return reinterpret_cast<std::uintptr_t>( dlsym( RTLD_DEFAULT, std::string( export_name ).c_str( ) ) );
	}
	std::uintptr_t get_module_interface( std::string_view name )
	{
		auto [ prefix, interface ] = split( name );
		if ( interface.empty( ) || interface.find( '\0' ) != interface.npos )
		{
			return 0;
		}
		auto create = [ & ]( const module& m ) -> std::uintptr_t {
			loaded_handle hold( m.path );
			if ( !hold.value )
			{
				return 0;
			}
			auto address = symbol( m, "CreateInterface" );
			if ( !address )
			{
				return 0;
			}
			int result = -1;
			auto object = call<void*>( address, std::string( interface ).c_str( ), &result );
			return result == 0 ? reinterpret_cast<std::uintptr_t>( object ) : 0;
		};
		if ( !prefix.empty( ) )
		{
			auto m = find_module( prefix );
			return m ? create( *m ) : 0;
		}
		for ( const auto& m : loaded_modules( ) )
		{
			if ( auto object = create( m ) )
			{
				return object;
			}
		}
		return 0;
	}
	std::uintptr_t resolve_in_bytes( std::span<const std::byte> bytes, std::string_view text, std::uintptr_t base )
	{
		auto p = parse( text );
		if ( !p )
		{
			return 0;
		}
		bool ambiguous = false;
		auto match = locate( bytes, *p, ambiguous );
		return match ? apply( bytes, *p, *match, base ) : 0;
	}
	std::vector<std::uintptr_t> find_patterns( const module& owner, std::string_view text )
	{
		struct cache_entry { std::mutex mutex; bool scanned{}; std::vector<std::uintptr_t> matches; };
		static std::mutex cache_mutex;
		static std::unordered_map<std::string, std::shared_ptr<cache_entry>> cache;
		std::shared_ptr<cache_entry> entry;
		if ( !owner.build_id.empty( ) && !owner.path.empty( ) )
		{
			std::string key = owner.path + '\n' + owner.build_id + '\n' + std::to_string( owner.base ) + '\n';
			for ( const auto& seg : owner.segments ) if ( seg.readable && seg.executable )
				key += std::to_string( seg.begin ) + ':' + std::to_string( seg.end ) + ';';
			key.append( text );
			std::lock_guard lock( cache_mutex );
			auto& value = cache[ std::move( key ) ];
			if ( !value ) value = std::make_shared<cache_entry>( );
			entry = value;
		}
		std::unique_lock<std::mutex> entry_lock;
		if ( entry )
		{
			entry_lock = std::unique_lock( entry->mutex );
			if ( entry->scanned ) return entry->matches;
		}
		const auto p = parse( text );
		if ( !p ) return {};
		const auto anchor = std::find_if( p->bytes.begin( ), p->bytes.end( ), []( const byte& b ) { return !b.wildcard; } ) - p->bytes.begin( );
		std::vector<std::uintptr_t> matches;
		for ( const auto& segment : owner.segments )
		{
			if ( !segment.readable || !segment.executable || segment.end <= segment.begin || segment.end - segment.begin < p->bytes.size( ) ) continue;
			const auto data = std::span( reinterpret_cast<const std::byte*>( segment.begin ), segment.end - segment.begin );
			const auto last = data.size( ) - p->bytes.size( );
			const auto* anchor_start = data.data( ) + anchor;
			const auto anchor_value = p->bytes[ anchor ].value;
			for ( std::size_t i = 0; i <= last; ++i )
			{
				const auto* hit = static_cast<const std::byte*>( std::memchr( anchor_start + i, anchor_value, last - i + 1 ) );
				if ( !hit ) break;
				i = static_cast<std::size_t>( hit - anchor_start );
				bool equal = true;
				for ( std::size_t j = 0; j < p->bytes.size( ); ++j )
				{
					if ( !p->bytes[ j ].wildcard && std::to_integer<unsigned char>( data[ i + j ] ) != p->bytes[ j ].value ) { equal = false; break; }
				}
				if ( !equal ) continue;
				const auto address = apply( data, *p, i, segment.begin );
				if ( !address || matches.size( ) == 4096 ) return {};
				matches.push_back( address );
			}
		}
		if ( entry ) { entry->matches = matches; entry->scanned = true; }
		return matches;
	}
	std::uintptr_t resolve_in_module( const module& owner, std::string_view text )
	{
		const auto matches = find_patterns( owner, text );
		if ( matches.size( ) != 1 && !owner.build_id.empty( ) )
		{
			static std::mutex reported_mutex;
			static std::unordered_map<std::string, bool> reported;
			const auto key = owner.path + '\n' + owner.build_id + '\n' + std::to_string( owner.base ) + '\n' + std::string( text );
			std::lock_guard lock( reported_mutex );
			if ( reported.emplace( key, true ).second )
				velocity::debug::log( "[error] pattern %s | module: %s | matches: %zu | pattern: %.*s", matches.empty( ) ? "not found" : "ambiguous", owner.name.c_str( ), matches.size( ), int( text.size( ) ), text.data( ) );
		}
		return matches.size( ) == 1 ? matches.front( ) : 0;
	}

	std::uintptr_t resolve_pattern( std::string_view text )
	{
		auto [ prefix, body ] = split( text );
		if ( prefix.empty( ) || prefix.ends_with( ".dll" ) )
		{
			return 0;
		}
		auto p = parse( body );
		auto m = find_module( prefix );
		if ( !p || !m )
		{
			return 0;
		}
		loaded_handle hold( m->path );
		if ( !hold.value )
		{
			return 0;
		}
		std::uintptr_t result = 0;
		bool found = false;
		for ( const auto& s : m->segments )
		{
			if ( !s.readable || s.end <= s.begin )
			{
				continue;
			}
			auto data = std::span( reinterpret_cast<const std::byte*>( s.begin ), s.end - s.begin );
			bool ambiguous = false;
			auto match = locate( data, *p, ambiguous );
			if ( ambiguous )
			{
				return 0;
			}
			if ( match )
			{
				if ( found )
				{
					return 0;
				}
				found = true;
				result = apply( data, *p, *match, s.begin );
			}
		}
		return result;
	}
	std::uintptr_t get_vfunc( std::uintptr_t object, std::size_t index )
	{
		if ( index > 4096 )
		{
			return 0;
		}
		auto table = safe_read<std::uintptr_t>( object );
		if ( !table || !*table ||
			 index > ( std::numeric_limits<std::uintptr_t>::max( ) - *table ) / sizeof( std::uintptr_t ) )
		{
			return 0;
		}
		return safe_read<std::uintptr_t>( *table + index * sizeof( std::uintptr_t ) ).value_or( 0 );
	}
	std::string read_string( std::uintptr_t address, std::size_t max_length )
	{
		if ( !address || max_length > 1024 * 1024 )
		{
			return { };
		}
		std::string result;
		result.reserve( std::min( max_length, std::size_t{ 256 } ) );

		long page_size = sysconf( _SC_PAGESIZE );
		if ( page_size <= 0 )
		{
			return { };
		}
		while ( result.size( ) < max_length )
		{
			auto current = address + result.size( );
			if ( current < address )
			{
				return { };
			}
			auto n = std::min(
				{ max_length - result.size( ), std::size_t( page_size - current % page_size ), std::size_t{ 256 } } );
			std::array<char, 256> buffer{ };
			if ( !copy_read( current, buffer.data( ), n ) )
			{
				return { };
			}
			auto end = std::find( buffer.begin( ), buffer.begin( ) + n, '\0' );
			result.append( buffer.begin( ), end );
			if ( end != buffer.begin( ) + n )
			{
				return result;
			}
		}
		return result;
	}
	static std::uintptr_t find_vtable_by_rtti_uncached( std::uintptr_t base, std::string_view class_name )
	{
		auto m = find_base( base );
		if ( !m || class_name.empty( ) )
		{
			return 0;
		}
		loaded_handle hold( m->path );
		if ( !hold.value )
		{
			return 0;
		}
		std::vector<std::uintptr_t> names;
		std::string encoded;
		bool nested = class_name.find( "::" ) != class_name.npos;
		if ( nested )
		{
			encoded = "N";
		}
		std::size_t start = 0;
		while ( start < class_name.size( ) )
		{
			auto end = class_name.find( "::", start );
			if ( end == class_name.npos )
			{
				end = class_name.size( );
			}
			auto part = class_name.substr( start, end - start );
			if ( part.empty( ) || part.find_first_of( "<> " ) != part.npos )
			{
				return 0;
			}
			encoded += std::to_string( part.size( ) );
			encoded += part;
			start = end + 2;
		}
		if ( nested )
		{
			encoded += 'E';
		}
		encoded += '\0';

		for ( const auto& seg : m->segments )
		{
			if ( seg.readable && !seg.executable )
			{
				auto* first = reinterpret_cast<const char*>( seg.begin );
				auto* end = reinterpret_cast<const char*>( seg.end );
				for ( auto* p = first; p < end; )
				{
					auto* match = std::search( p, end, encoded.begin( ), encoded.end( ) );
					if ( match == end )
					{
						break;
					}
					names.push_back( reinterpret_cast<std::uintptr_t>( match ) );
					p = match + 1;
				}
			}
		}
		if ( names.empty( ) )
		{
			return 0;
		}
		auto word = []( std::uintptr_t p ) {
			std::uintptr_t value;
			std::memcpy( &value, reinterpret_cast<const void*>( p ), sizeof( value ) );
			return value;
		};
		std::vector<std::uintptr_t> typeinfos;
		for ( const auto& seg : m->segments )
		{
			if ( seg.readable && !seg.executable )
			{
				for ( auto p = ( seg.begin + 7 ) & ~std::uintptr_t{ 7 }; p + 16 <= seg.end; p += 8 )
				{
					auto name = word( p + 8 );
					if ( word( p ) && std::find( names.begin( ), names.end( ), name ) != names.end( ) )
					{
						typeinfos.push_back( p );
					}
				}
			}
		}
		auto owners = loaded_modules( );
		for ( const auto& seg : m->segments )
		{
			if ( seg.readable && !seg.executable )
			{
				for ( auto p = ( seg.begin + 7 ) & ~std::uintptr_t{ 7 }; p + 24 <= seg.end; p += 8 )
				{
					if ( word( p ) != 0 )
					{
						continue;
					}
					auto type = word( p + 8 );
					if ( std::find( typeinfos.begin( ), typeinfos.end( ), type ) == typeinfos.end( ) )
					{
						continue;
					}
					auto first = word( p + 16 );
					if ( !first )
					{
						continue;
					}
					for ( const auto& owner : owners )
					{
						for ( const auto& code : owner.segments )
						{
							if ( code.executable && first >= code.begin && first < code.end )
							{
								return p + 16;
							}
						}
					}
				}
			}
		}
		return 0;
	}
	std::uintptr_t find_vtable_by_rtti( std::uintptr_t base, std::string_view class_name )
	{
		const auto owner = find_base( base );
		if ( !owner || class_name.empty( ) ) return 0;
		if ( owner->build_id.empty( ) ) return find_vtable_by_rtti_uncached( base, class_name );
		struct cache_entry { std::mutex mutex; bool scanned{}; std::uintptr_t result{}; };
		static std::mutex cache_mutex;
		static std::unordered_map<std::string, std::shared_ptr<cache_entry>> cache;
		const auto key = owner->path + '\n' + owner->build_id + '\n' + std::to_string( base ) + '\n' + std::string( class_name );
		std::shared_ptr<cache_entry> entry;
		{
			std::lock_guard lock( cache_mutex );
			auto& value = cache[ key ];
			if ( !value ) value = std::make_shared<cache_entry>( );
			entry = value;
		}
		std::lock_guard lock( entry->mutex );
		if ( !entry->scanned )
		{
			entry->result = find_vtable_by_rtti_uncached( base, class_name );
			entry->scanned = true;
			if ( !entry->result ) velocity::debug::log( "[error] RTTI not found | module: %s | class: %.*s", owner->name.c_str( ), int( class_name.size( ) ), class_name.data( ) );
		}
		return entry->result;
	}
	std::uintptr_t find_global_instance_by_vtable( std::uintptr_t base, std::uintptr_t table )
	{
		auto m = find_base( base );
		if ( !m || !table )
		{
			return 0;
		}
		loaded_handle hold( m->path );
		if ( !hold.value )
		{
			return 0;
		}
		for ( const auto& s : m->segments )
		{
			if ( s.readable && s.writable )
			{
				for ( auto ptr = ( s.begin + 7 ) & ~std::uintptr_t{ 7 }; ptr + sizeof( std::uintptr_t ) <= s.end;
					  ptr += sizeof( std::uintptr_t ) )
				{
					std::uintptr_t value;
					std::memcpy( &value, reinterpret_cast<const void*>( ptr ), sizeof( value ) );
					if ( value == table )
					{
						return ptr;
					}
				}
			}
		}
		return 0;
	}
	std::uintptr_t find_instance_by_rtti( std::uintptr_t base, std::string_view name )
	{
		return find_global_instance_by_vtable( base, find_vtable_by_rtti( base, name ) );
	}
} // namespace memory
