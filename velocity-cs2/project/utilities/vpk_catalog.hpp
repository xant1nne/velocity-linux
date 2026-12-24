
// ================================================================================
// Origin: @imguisource_bot
// Community:
//  - ImGui Source: @ImGui_Source_FIXNEY
//  - shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <external/nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace vpk_catalog {
	using json = nlohmann::json;
	inline void merge( json& target, const json& source )
	{
		for ( const auto& [ key, value ] : source.items( ) )
		{
			if ( value.is_object( ) && target.contains( key ) && target[ key ].is_object( ) ) merge( target[ key ], value );
			else target[ key ] = value;
		}
	}
	class keyvalues {
		std::string_view text;
		std::size_t position{};
		bool quoted{};
		std::string token( )
		{
			quoted = false;
			for ( ;; )
			{
				while ( position < text.size( ) && std::isspace( static_cast<unsigned char>( text[ position ] ) ) ) ++position;
				if ( text.substr( position, 2 ) != "//" ) break;
				const auto end = text.find( '\n', position );
				position = end == text.npos ? text.size( ) : end;
			}
			if ( position == text.size( ) ) return {};
			const auto first = text[ position++ ];
			if ( first == '{' || first == '}' ) return std::string( 1, first );
			std::string result;
			if ( first != '"' )
			{
				result += first;
				while ( position < text.size( ) && !std::isspace( static_cast<unsigned char>( text[ position ] ) ) && text[ position ] != '{' && text[ position ] != '}' ) result += text[ position++ ];
				return result;
			}
			quoted = true;
			while ( position < text.size( ) )
			{
				auto c = text[ position++ ];
				if ( c == '"' ) return result;
				if ( c == '\\' && position < text.size( ) )
				{
					const auto escaped = text[ position++ ];
					if ( escaped == 'n' ) c = '\n';
					else if ( escaped == 'r' ) c = '\r';
					else if ( escaped == 't' ) c = '\t';
					else if ( escaped == '"' || escaped == '\\' ) c = escaped;
					else { result += '\\'; c = escaped; }
				}
				result += c;
			}
			throw std::runtime_error( "unterminated KeyValues string" );
		}
		json block( unsigned depth )
		{
			if ( depth > 64 ) throw std::runtime_error( "KeyValues nesting limit" );
			auto result = json::object( );
			for ( ;; )
			{
				const auto key = token( );
				if ( !quoted && key.empty( ) && position == text.size( ) )
				{
					if ( depth ) throw std::runtime_error( "unterminated KeyValues block" );
					return result;
				}
				if ( !quoted && key == "}" )
				{
					if ( !depth ) throw std::runtime_error( "unexpected KeyValues brace" );
					return result;
				}
				const auto value = token( );
				if ( !quoted && ( value == "}" || ( value.empty( ) && position == text.size( ) ) ) ) throw std::runtime_error( "missing KeyValues value" );
				const auto entry = !quoted && value == "{" ? block( depth + 1 ) : json( value );
				if ( entry.is_object( ) && result.contains( key ) && result[ key ].is_object( ) ) merge( result[ key ], entry );
				else result[ key ] = entry;
			}
		}
	public:
		explicit keyvalues( std::string_view source ) : text( source.starts_with( "\xef\xbb\xbf" ) ? source.substr( 3 ) : source ) {}
		json parse( ) { return block( 0 ); }
	};
	struct entry { std::uint16_t archive{}; std::uint32_t offset{}, length{}; std::string preload; };
	class archive {
		std::filesystem::path directory;
		std::vector<char> tree;
		std::size_t position{}, end{};
		template<class T> T take( )
		{
			if ( position > end || sizeof( T ) > end - position ) throw std::runtime_error( "truncated VPK tree" );
			T value{}; std::memcpy( &value, tree.data( ) + position, sizeof( value ) ); position += sizeof( value ); return value;
		}
		std::string string( )
		{
			const auto begin = position;
			while ( position < end && tree[ position ] ) ++position;
			if ( position == end ) throw std::runtime_error( "unterminated VPK path" );
			return std::string( tree.data( ) + begin, position++ - begin );
		}
	public:
		std::map<std::string, entry> entries;
		explicit archive( const std::filesystem::path& path ) : directory( path )
		{
			std::ifstream file( directory / "pak01_dir.vpk", std::ios::binary | std::ios::ate );
			const auto size = file.tellg( );
			if ( !file || size < 12 || size > 128 * 1024 * 1024 ) throw std::runtime_error( "invalid VPK directory size" );
			tree.resize( static_cast<std::size_t>( size ) ); file.seekg( 0 );
			if ( !file.read( tree.data( ), tree.size( ) ) ) throw std::runtime_error( "cannot read VPK directory" );
			end = tree.size( );
			if ( take<std::uint32_t>( ) != 0x55aa1234 ) throw std::runtime_error( "invalid VPK signature" );
			const auto version = take<std::uint32_t>( ), tree_size = take<std::uint32_t>( );
			if ( version != 1 && version != 2 ) throw std::runtime_error( "unsupported VPK version" );
			position = version == 2 ? 28 : 12;
			if ( position > tree.size( ) || tree_size > tree.size( ) - position ) throw std::runtime_error( "invalid VPK tree size" );
			end = position + tree_size;
			for ( auto extension = string( ); !extension.empty( ); extension = string( ) )
				for ( auto folder = string( ); !folder.empty( ); folder = string( ) )
					for ( auto name = string( ); !name.empty( ); name = string( ) )
					{
						( void )take<std::uint32_t>( ); const auto preload = take<std::uint16_t>( );
						entry value; value.archive = take<std::uint16_t>( ); value.offset = take<std::uint32_t>( ); value.length = take<std::uint32_t>( );
						if ( take<std::uint16_t>( ) != 0xffff || preload > end - position ) throw std::runtime_error( "invalid VPK entry" );
						value.preload.assign( tree.data( ) + position, preload ); position += preload;
						const auto key = ( folder == " " ? "" : folder + "/" ) + name + ( extension == " " ? "" : "." + extension );
						if ( !entries.emplace( key, std::move( value ) ).second ) throw std::runtime_error( "duplicate VPK path" );
					}
		}
		std::size_t embedded_offset( ) const { return end; }

		std::string read( const std::string& name ) const
		{
			const auto& value = entries.at( name );
			if ( value.length == 0 )
			{
				return value.preload;
			}
			if ( value.length > 32 * 1024 * 1024 )
			{
				throw std::runtime_error( "oversized VPK metadata" );
			}

			std::ostringstream filename;
			filename << "pak01_";
			filename.width( 3 );
			filename.fill( '0' );
			filename << value.archive << ".vpk";

			const auto embedded = value.archive == 0x7fff;
			std::ifstream file( directory / ( embedded ? "pak01_dir.vpk" : filename.str( ) ), std::ios::binary );
			file.seekg( std::uint64_t( value.offset ) + ( embedded ? end : 0 ) );

			std::string result = value.preload;
			result.resize( result.size( ) + value.length );
			if ( !file.read( result.data( ) + value.preload.size( ), value.length ) )
			{
				throw std::runtime_error( "truncated VPK metadata" );
			}

			return result;
		}
	};
	inline std::string lower( std::string value ) { for ( auto& c : value ) if ( c >= 'A' && c <= 'Z' ) c += 'a' - 'A'; return value; }
	inline json extract( const std::filesystem::path& directory )
	{
		archive vpk( directory );
		const auto items = keyvalues( vpk.read( "scripts/items/items_game.txt" ) ).parse( ).at( "items_game" );
		const auto language = keyvalues( vpk.read( "resource/csgo_english.txt" ) ).parse( ).at( "lang" ).at( "Tokens" );
		std::map<std::string, std::string> translations;
		for ( const auto& [ key, value ] : language.items( ) ) translations[ lower( key ) ] = value.get<std::string>( );
		const auto localized = [ & ]( std::string token, const std::string& fallback ) { while ( token.starts_with( '#' ) ) token.erase( 0, 1 ); const auto it = translations.find( lower( token ) ); return it == translations.end( ) ? fallback : it->second; };
		const auto rarity = [ & ]( const std::string& name ) { return items.at( "rarities" ).contains( name ) ? std::stoi( items.at( "rarities" ).at( name ).at( "value" ).get<std::string>( ) ) : 1; };
		std::function<json( const json&, std::set<std::string> )> resolve;
		resolve = [ & ]( const json& item, std::set<std::string> visited ) {
			if ( visited.size( ) > 64 ) throw std::runtime_error( "item prefab nesting limit" );
			auto result = json::object( ); std::istringstream names( item.value( "prefab", "" ) );
			for ( std::string name; names >> name; ) { auto branch = visited; if ( !branch.insert( name ).second ) throw std::runtime_error( "cyclic item prefab" ); merge( result, resolve( items.at( "prefabs" ).value( name, json::object( ) ), std::move( branch ) ) ); }
			merge( result, item ); return result;
		};
		auto definitions = json::array( ), paints = json::array( );
		const std::set<std::string> omitted{ "weapon_flashbang", "weapon_hegrenade", "weapon_smokegrenade", "weapon_molotov", "weapon_decoy", "weapon_incgrenade", "weapon_c4", "weapon_healthshot", "weapon_taser", "weapon_knifegg" };
		for ( const auto& [ key, raw ] : items.at( "items" ).items( ) )
		{
			int index{}; const auto number = std::from_chars( key.data( ), key.data( ) + key.size( ), index );
			if ( number.ec != std::errc{} || number.ptr != key.data( ) + key.size( ) || index <= 0 || index >= 32768 ) continue;
			const auto item = resolve( raw, {} ); const auto name = item.value( "name", "" ), cls = item.value( "item_class", "" );
			const std::string category = name.starts_with( "customplayer_" ) ? "agent" : cls == "wearable_item" && ( name.find( "glove" ) != name.npos || name.find( "handwrap" ) != name.npos ) ? "glove" : cls.starts_with( "weapon_knife" ) || cls == "weapon_bayonet" ? "knife" : cls.starts_with( "weapon_" ) && !omitted.contains( cls ) ? "gun" : "other";
			if ( category == "other" ) continue;
			const auto used = item.value( "used_by_classes", json::object( ) );
			definitions.push_back( { { "def_index", index }, { "name", name }, { "item_class", cls }, { "localized_name", localized( item.value( "item_name", "" ), name ) }, { "model_player", item.value( "model_player", "" ) }, { "image_inventory", item.value( "image_inventory", "" ) }, { "loadout_slot", category == "agent" ? 38 : category == "glove" ? 41 : 0 }, { "used_by_classes", ( used.value( "terrorists", "" ) == "1" ? 4 : 0 ) | ( used.value( "counter-terrorists", "" ) == "1" ? 8 : 0 ) }, { "category", category }, { "rarity", rarity( item.value( "item_rarity", "common" ) ) } } );
		}
		for ( const auto& [ key, item ] : items.at( "paint_kits" ).items( ) )
		{
			int id{}; const auto number = std::from_chars( key.data( ), key.data( ) + key.size( ), id );
			if ( number.ec != std::errc{} || number.ptr != key.data( ) + key.size( ) || id == 9001 ) continue;
			const auto name = item.value( "name", "" ), token = item.value( "description_tag", "" );
			paints.push_back( { { "id", id }, { "name", name }, { "desc_token", item.value( "description_string", "" ) }, { "name_token", token }, { "localized_name", localized( token, name ) }, { "wear_min", std::stod( item.value( "wear_remap_min", "0" ) ) }, { "wear_max", std::stod( item.value( "wear_remap_max", "1" ) ) }, { "legacy_model", item.value( "use_legacy_model", "0" ) == "1" }, { "rarity", rarity( items.at( "paint_kits_rarity" ).value( name, "common" ) ) } } );
		}
		std::sort( definitions.begin( ), definitions.end( ), []( const auto& a, const auto& b ) { return a.at( "def_index" ) < b.at( "def_index" ); } );
		std::sort( paints.begin( ), paints.end( ), []( const auto& a, const auto& b ) { return a.at( "id" ) < b.at( "id" ); } );
		auto images = json::object( );
		for ( const auto& [ path, value ] : vpk.entries )
		{
			if ( !path.starts_with( "panorama/images/econ/" ) || !path.ends_with( ".vtex_c" ) ) continue;
			std::string prefix; constexpr char hex[] = "0123456789abcdef";
			for ( unsigned char c : value.preload ) { prefix += hex[ c >> 4 ]; prefix += hex[ c & 15 ]; }
			images[ path.substr( 16, path.size( ) - 16 - 7 ) ] = json::array( { value.archive, value.offset, value.length, prefix } );
		}
		return { { "version", 1 }, { "definitions", definitions }, { "paint_kits", paints }, { "images", images }, { "embedded_data_offset", vpk.embedded_offset( ) } };
	}
}
