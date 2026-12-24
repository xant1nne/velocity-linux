
// ================================================================================
// Сурс взят из бота @imguisource_bot
// Подпишись на ImGui Source: t.me/ImGui_Source_FIXNEY
// Подпишись на shit src 🧨: t.me/il2cpp_src
// ================================================================================

#include <core/systems/schemas.hpp>
#include <algorithm>
#include <cstring>
#include <mutex>
#include <set>
#include <chrono>
#include <dlfcn.h>

namespace systems {
	namespace {
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) {
				return segment.readable && !segment.executable && address >= segment.begin && address < segment.end && size <= segment.end - address;
			} );
		}
		std::optional<std::string> identifier( const memory::module& module, std::uintptr_t address )
		{
			std::string value;
			for ( unsigned i = 0; i < 128; ++i )
			{
				if ( !contains( module, address, 1 ) ) return {};
				const auto c = memory::safe_read<unsigned char>( address++ );
				if ( !c ) return {};
				if ( !*c ) return value.empty( ) ? std::nullopt : std::optional{ value };
				if ( !( ( *c >= 'a' && *c <= 'z' ) || ( *c >= 'A' && *c <= 'Z' ) || *c == '_' || ( i && *c >= '0' && *c <= '9' ) ) ) return {};
				value += static_cast<char>( *c );
			}
			return {};
		}
	}
	std::optional<schema_class> discover_schema_class( const memory::module& module, std::string_view name )
	{
		if ( name.empty( ) || name.size( ) >= 128 || name.find( '\0' ) != name.npos ) return {};
		struct image { std::uintptr_t base; std::vector<std::byte> bytes; };
		std::vector<image> images;
		std::set<std::uintptr_t> names;
		const auto terminated = std::string( name ) + '\0';
		for ( const auto& segment : module.segments )
		{
			if ( !segment.readable || segment.executable || segment.end <= segment.begin ) continue;
			image data{ segment.begin, std::vector<std::byte>( segment.end - segment.begin ) };
			if ( !memory::copy_read( data.base, data.bytes.data( ), data.bytes.size( ) ) ) return {};
			const auto* first = reinterpret_cast<const char*>( data.bytes.data( ) );
			const auto* end = first + data.bytes.size( );
			for ( auto* p = first; p < end; )
			{
				p = std::search( p, end, terminated.begin( ), terminated.end( ) );
				if ( p == end ) break;
				names.insert( data.base + ( p++ - first ) );
			}
			images.push_back( std::move( data ) );
		}
		if ( names.empty( ) ) return {};
		std::optional<schema_class> result;
		for ( const auto& image : images )
		{
			const auto first = ( sizeof( std::uintptr_t ) - image.base % sizeof( std::uintptr_t ) ) % sizeof( std::uintptr_t );
			for ( auto offset = first; offset + sizeof( std::uintptr_t ) <= image.bytes.size( ); offset += sizeof( std::uintptr_t ) )
			{
				std::uintptr_t pointer{};
				std::memcpy( &pointer, image.bytes.data( ) + offset, sizeof( pointer ) );
				if ( !names.contains( pointer ) || image.base + offset < 8 ) continue;
				const auto record = image.base + offset - 8;
				if ( !contains( module, record, 0x38 ) ) continue;
				const auto size = memory::safe_read<std::uint32_t>( record + 0x20 ).value_or( 0 );
				const auto count = memory::safe_read<std::uint16_t>( record + 0x24 ).value_or( 0 );
				const auto fields = memory::safe_read<std::uintptr_t>( record + 0x30 ).value_or( 0 );
				if ( size < 8 || size > 0x100000 || !count || count > 4096 || !contains( module, fields, std::size_t( count ) * 0x20 ) ) continue;
				schema_class candidate{ size, {} };
				bool valid = true;
				for ( unsigned i = 0; i < count; ++i )
				{
					const auto field = fields + i * 0x20;
					const auto text = identifier( module, memory::safe_read<std::uintptr_t>( field ).value_or( 0 ) );
					const auto value = memory::safe_read<std::uint32_t>( field + 0x10 );
					if ( !text || !value || *value >= size || !candidate.fields.emplace( fnv1a::runtime_hash( text->c_str( ) ), *value ).second )
					{
						valid = false;
						break;
					}
				}
				if ( !valid ) continue;
				// Even identical duplicate records are ambiguous; never choose the first match.
				if ( result ) return {};
				result = std::move( candidate );
			}
		}
		return result;
	}
	std::optional<std::uint32_t> schemas::try_lookup( const char* class_name, std::uint32_t field_hash )
	{
		if ( !class_name || !*class_name ) return {};
		static std::mutex mutex;
		static std::optional<memory::module> client;
		static auto next_module_check = std::chrono::steady_clock::time_point{};
		static std::uintptr_t base{};
		static std::string build;
		static std::map<std::string, std::optional<schema_class>, std::less<>> classes;
		const std::lock_guard lock( mutex );
		const auto now = std::chrono::steady_clock::now( );
		if ( !client && now >= next_module_check )
		{
			auto candidate = memory::find_module( "libclient.so" );
			// Retain the module while cached schema addresses are in use.
			if ( candidate && dlopen( candidate->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ) ) client = std::move( candidate );
			next_module_check = now + std::chrono::seconds( 1 );
		}
		if ( !client ) return {};
		if ( base != client->base || build != client->build_id )
		{
			classes.clear( );
			base = client->base;
			build = client->build_id;
		}
		auto it = classes.find( class_name );
		if ( it == classes.end( ) ) it = classes.emplace( class_name, discover_schema_class( *client, class_name ) ).first;
		if ( !it->second ) return {};
		const auto field = it->second->fields.find( field_hash );
		return field == it->second->fields.end( ) ? std::nullopt : std::optional{ field->second };
	}
	std::uint32_t schemas::lookup( const char* name, std::uint32_t hash )
	{
		return try_lookup( name, hash ).value_or( 0 );
	}
} // namespace systems
