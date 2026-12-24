
// ================================================================================
// Do not re-upload without credits:
// Bot: @imguisource_bot
// ImGui Source: @ImGui_Source_FIXNEY
// shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once

#include <external/nlohmann/json.hpp>
#include <lz4.h>
#include <external/meshoptimizer/meshoptimizer.h>
#include <external/bc7.hpp>
#include <filesystem>
#include <fstream>
#include <span>
#include <stdexcept>
#include <limits>
#include <array>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <iterator>
#include <cctype>
#include <mutex>
#include <unordered_map>
#include <external/directxmath/DirectXMath.h>
#include <source_location>

namespace model_thumbnail {
	using json = nlohmann::json;
	using bytes = std::vector<unsigned char>;
	using view = std::span<const unsigned char>;
	constexpr unsigned width = 256, height = 320;
	constexpr unsigned inspect_width = 768, inspect_height = 960;
	constexpr unsigned max_skin_bones = 960;
	inline void require( bool ok, const std::source_location& where = std::source_location::current( ) )
	{
		if ( !ok )
		{
			throw std::runtime_error( std::string( "unsupported model resource at " ) +
									  std::filesystem::path( where.file_name( ) ).filename( ).string( ) + ":" +
									  std::to_string( where.line( ) ) );
		}
	}
	inline view slice( view b, size_t p, size_t n )
	{
		require( p <= b.size( ) && n <= b.size( ) - p );
		return b.subspan( p, n );
	}
	template <class T> T at( view b, size_t p )
	{
		T v{ };
		auto s = slice( b, p, sizeof( T ) );
		std::memcpy( &v, s.data( ), sizeof( T ) );
		return v;
	}
	inline uint32_t u32( view b, size_t p )
	{
		return at<uint32_t>( b, p );
	}

	inline bytes file( const std::filesystem::path& root, const std::string& path )
	{
		auto rel = std::filesystem::path( path );
		require( !rel.is_absolute( ) );
		for ( const auto& c : rel )
		{
			require( c != ".." );
		}
		auto read = []( const std::filesystem::path& path, size_t offset, size_t length ) {
			require( length > 0 && length <= 128 * 1024 * 1024 );
			std::ifstream stream( path, std::ios::binary );
			require( bool( stream ) );
			stream.seekg( offset );
			bytes out( length );
			stream.read( reinterpret_cast<char*>( out.data( ) ), length );
			require( bool( stream ) );
			return out;
		};
		{
			std::ifstream stream( root / rel, std::ios::binary | std::ios::ate );
			if ( stream )
			{
				auto n = stream.tellg( );
				require( n > 0 && n <= 128 * 1024 * 1024 );
				return read( root / rel, 0, size_t( n ) );
			}
		}
		struct location {
			uint16_t archive;
			uint32_t offset, length;
			bytes preload;
		};
		struct archive_index {
			std::unordered_map<std::string, location> files;
			size_t payload{ };
		};
		static std::mutex mutex;
		static std::unordered_map<std::wstring, archive_index> indexes;
		std::lock_guard lock( mutex );
		auto root_key = root.wstring( );
		auto found = indexes.find( root_key );
		if ( found == indexes.end( ) )
		{
			auto header = read( root / "pak01_dir.vpk", 0, 28 );
			require( u32( header, 0 ) == 0x55aa1234 && u32( header, 4 ) == 2 );
			size_t size = u32( header, 8 );
			require( size < 64 * 1024 * 1024 );
			auto tree = read( root / "pak01_dir.vpk", 28, size );
			archive_index index;
			index.payload = 28 + size;
			size_t cursor = 0;
			auto string = [ & ]( ) {
				size_t start = cursor;
				while ( cursor < tree.size( ) && tree[ cursor ] )
				{
					++cursor;
				}
				require( cursor < tree.size( ) );
				std::string result( reinterpret_cast<const char*>( tree.data( ) + start ), cursor - start );
				++cursor;
				return result;
			};
			for ( auto ext = string( ); !ext.empty( ); ext = string( ) )
			{
				for ( auto folder = string( ); !folder.empty( ); folder = string( ) )
				{
					for ( auto name = string( ); !name.empty( ); name = string( ) )
					{
						auto n = at<uint16_t>( tree, cursor + 4 );
						location item{
							at<uint16_t>( tree, cursor + 6 ), u32( tree, cursor + 8 ), u32( tree, cursor + 12 ), {}
						};
						require( at<uint16_t>( tree, cursor + 16 ) == 0xffff );
						cursor += 18;
						auto preload = slice( tree, cursor, n );
						item.preload.assign( preload.begin( ), preload.end( ) );
						cursor += n;
						if ( ext == "vmdl_c" || ext == "vmesh_c" || ext == "vmat_c" || ext == "vtex_c" ||
							 ext == "vnmclip_c" || ext == "vnmskel_c" || ext == "vsvg_c" )
						{
							index.files.emplace( ( folder == " " ? std::string{ } : folder + "/" ) + name + "." + ext,
												 std::move( item ) );
						}
					}
				}
			}
			found = indexes.emplace( root_key, std::move( index ) ).first;
		}
		auto item = found->second.files.find( path );
		require( item != found->second.files.end( ) );
		auto& where = item->second;
		bytes result = where.preload;
		if ( where.length )
		{
			auto archive = where.archive == 0x7fff ? root / "pak01_dir.vpk"
												   : root / ( "pak01_" +
															  ( where.archive < 10	  ? std::string( "00" )
																: where.archive < 100 ? std::string( "0" )
																					  : std::string{ } ) +
															  std::to_string( where.archive ) + ".vpk" );
			auto tail =
				read( archive, where.offset + ( where.archive == 0x7fff ? found->second.payload : 0 ), where.length );
			result.insert( result.end( ), tail.begin( ), tail.end( ) );
		}
		require( !result.empty( ) );
		return result;
	}

	struct block {
		std::string tag;
		view data;
	};
	inline std::vector<block> blocks( view b )
	{
		require( at<uint16_t>( b, 4 ) == 12 );
		auto p = size_t( u32( b, 8 ) ) + 8;
		auto n = u32( b, 12 );
		require( n > 0 && n <= 1024 && p <= b.size( ) && n <= ( b.size( ) - p ) / 12 );
		std::vector<block> r;
		for ( unsigned i = 0; i < n; ++i, p += 12 )
		{
			auto tag = slice( b, p, 4 );
			r.push_back( { std::string( reinterpret_cast<const char*>( tag.data( ) ), 4 ),
						   slice( b, p + 4 + u32( b, p + 4 ), u32( b, p + 8 ) ) } );
		}
		return r;
	}
	inline bytes unpack( view b, int n, unsigned method )
	{
		require( n >= 0 && n <= 64 * 1024 * 1024 && method <= 1 );
		bytes out( n );
		if ( method == 0 )
		{
			require( b.size( ) == out.size( ) );
			std::copy( b.begin( ), b.end( ), out.begin( ) );
		}
		else
		{
			require( LZ4_decompress_safe( reinterpret_cast<const char*>( b.data( ) ),
										  reinterpret_cast<char*>( out.data( ) ), int( b.size( ) ), n ) == n );
		}
		return out;
	}
	struct lanes {
		std::array<view, 9> data{ };
		std::array<size_t, 9> cursor{ };
		size_t init( view b, std::array<int, 4> counts, size_t p = 0 )
		{
			size_t i = 0;
			for ( unsigned w : { 1u, 2u, 4u, 8u } )
			{
				int n = counts[ i++ ];
				require( n >= 0 );
				if ( n )
				{
					p = ( p + w - 1 ) & ~size_t( w - 1 );
				}
				data[ w ] = slice( b, p, size_t( n ) * w );
				p += size_t( n ) * w;
			}
			return p;
		}
		template <class T> T read( unsigned w )
		{
			auto v = at<T>( data[ w ], cursor[ w ] );
			cursor[ w ] += sizeof( T );
			return v;
		}
	};
	class kv_reader {
		bytes a, b, blob_data;
		lanes aux, main;
		view types, objects, blob_sizes;
		size_t bp{ }, blp{ }, tp{ }, op{ }, budget{ 2000000 };
		bool v5{ };
		std::vector<std::string> strings;
		unsigned type( )
		{
			auto t = at<unsigned char>( types, tp++ );
			tp += bool( t & 128 ) + bool( t & 64 );
			require( tp <= types.size( ) );
			return t & 63;
		}
		std::string string( )
		{
			auto i = main.read<int32_t>( 4 );
			require( i >= -1 && i < int( strings.size( ) ) );
			return i < 0 ? std::string{ } : strings[ i ];
		}
		json value( unsigned t, lanes& l, unsigned depth )
		{
			require( depth < 64 && budget-- > 0 );
			switch ( t )
			{
			case 1:
				return nullptr;
			case 13:
				return true;
			case 14:
				return false;
			case 15:
				return 0;
			case 16:
				return 1;
			case 17:
				return 0.;
			case 18:
				return 1.;
			case 26:
				return 0u;
			case 27:
				return 1u;
			case 2:
				return bool( l.read<uint8_t>( 1 ) );
			case 3:
				return l.read<int64_t>( 8 );
			case 4:
				return l.read<uint64_t>( 8 );
			case 5:
				return l.read<double>( 8 );
			case 11:
				return l.read<int32_t>( 4 );
			case 12:
				return l.read<uint32_t>( 4 );
			case 19:
				return l.read<float>( 4 );
			case 20:
				return l.read<int16_t>( 2 );
			case 21:
				return l.read<uint16_t>( 2 );
			case 22:
				return l.read<int8_t>( 1 );
			case 23:
				return l.read<uint8_t>( 1 );
			case 6:
				return string( );
			case 7: {
				int n = at<int>( blob_sizes, blp );
				blp += 4;
				require( n >= 0 );
				auto raw = slice( blob_data, bp, n );
				bp += n;
				return json::binary( bytes( raw.begin( ), raw.end( ) ) );
			}
			case 8: {
				auto n = l.read<int32_t>( 4 );
				require( n >= 0 && n <= 1000000 );
				auto r = json::array( );
				for ( int i = 0; i < n; ++i )
				{
					r.push_back( value( type( ), l, depth + 1 ) );
				}
				return r;
			}
			case 10:
			case 24:
			case 25: {
				auto n = t == 10 ? l.read<int32_t>( 4 ) : int( l.read<uint8_t>( 1 ) );
				require( n >= 0 && n <= 1000000 );
				auto sub = type( );
				auto r = json::array( );
				for ( int i = 0; i < n; ++i )
				{
					r.push_back( value( sub, t == 25 ? aux : l, depth + 1 ) );
				}
				return r;
			}
			case 9: {
				int n;
				if ( v5 )
				{
					n = at<int32_t>( objects, op );
					op += 4;
				}
				else
				{
					n = l.read<int32_t>( 4 );
				}
				require( n >= 0 && n <= 100000 );
				auto r = json::object( );
				for ( int i = 0; i < n; ++i )
				{
					auto sub = type( );
					auto key = string( );
					r[ key ] = value( sub, l, depth + 1 );
				}
				return r;
			}
			default:
				throw std::runtime_error( "unsupported KV3 value" );
			}
		}

	public:
		json parse( view data )
		{
			auto magic = u32( data, 0 );
			require( magic == 0x4b563304 || magic == 0x4b563305 );
			v5 = magic == 0x4b563305;
			auto method = u32( data, 20 );
			require( at<uint16_t>( data, 24 ) == 0 );
			view blob_table;
			size_t blob_start = 0;
			auto blobs = u32( data, 56 );
			require( blobs <= 1024 );
			auto counts = std::array<int, 4>{ at<int>( data, 28 ), at<int>( data, 64 ), at<int>( data, 32 ),
											  at<int>( data, 36 ) };
			auto nt = u32( data, 40 );
			if ( v5 )
			{
				auto u1 = u32( data, 72 ), c1 = u32( data, 76 ), u2 = u32( data, 80 ), c2 = u32( data, 84 );
				a = unpack( slice( data, 120, method ? c1 : u1 ), u1, method );
				b = unpack( slice( data, 120 + ( method ? c1 : u1 ), method ? c2 : u2 ), u2, method );
				aux.init( a, counts );
				auto no = u32( data, 108 );
				objects = slice( b, 0, size_t( no ) * 4 );
				auto end = main.init(
					b, { at<int>( data, 88 ), at<int>( data, 92 ), at<int>( data, 96 ), at<int>( data, 100 ) },
					objects.size( ) );
				types = slice( b, end, nt );
				if ( blobs )
				{
					blob_table = slice( b, end + nt, b.size( ) - ( end + nt ) );
				}
				blob_start = 120 + ( method ? c1 + c2 : u1 + u2 );
				int ns = aux.read<int>( 4 );
				require( ns >= 0 && ns <= 100000 );
				for ( int i = 0; i < ns; ++i )
				{
					auto& p = aux.cursor[ 1 ];
					auto s = aux.data[ 1 ];
					size_t e = p;
					while ( e < s.size( ) && s[ e ] )
					{
						++e;
					}
					require( e < s.size( ) );
					strings.emplace_back( reinterpret_cast<const char*>( s.data( ) + p ), e - p );
					p = e + 1;
				}
			}
			else
			{
				auto n = u32( data, 48 ), c = u32( data, 52 );
				b = unpack( slice( data, 72, method ? c : n ), n, method );
				auto end = ( main.init( b, counts ) + 7 ) & ~size_t( 7 );
				auto start = end;
				int ns = main.read<int>( 4 );
				require( ns >= 0 && ns <= 100000 );
				for ( int i = 0; i < ns; ++i )
				{
					size_t e = end;
					while ( e < b.size( ) && b[ e ] )
					{
						++e;
					}
					require( e < b.size( ) );
					strings.emplace_back( reinterpret_cast<const char*>( b.data( ) + end ), e - end );
					end = e + 1;
				}
				require( end <= start + nt );
				types = slice( b, end, start + nt - end );
				if ( blobs )
				{
					blob_table = slice( b, start + nt, b.size( ) - ( start + nt ) );
				}
				blob_start = 72 + ( method ? c : n );
			}
			if ( blobs )
			{
				blob_sizes = slice( blob_table, 0, size_t( blobs ) * 4 );
				require( u32( blob_table, size_t( blobs ) * 4 ) == 0xffeedd00 );
				const auto total = u32( data, 60 );
				require( total <= 64 * 1024 * 1024 );
				blob_data.resize( total );
				size_t produced = 0, table = size_t( blobs ) * 4 + 4, input = blob_start;
				for ( unsigned i = 0; i < blobs; ++i )
				{
					auto n = u32( blob_sizes, i * 4 );
					require( n <= total - produced );
					size_t end = produced + n;
					if ( !method )
					{
						auto raw = slice( data, input, n );
						std::copy( raw.begin( ), raw.end( ), blob_data.begin( ) + produced );
						input += n;
						produced = end;
					}
					else
					{
						auto frame = at<uint16_t>( data, 26 );
						require( frame > 0 );
						while ( produced < end )
						{
							auto length = at<uint16_t>( blob_table, table );
							table += 2;
							auto raw = slice( data, input, length );
							input += length;
							auto output = std::min<size_t>( frame, end - produced ),
								 dict = std::min<size_t>( produced, 65536 );
							int read = LZ4_decompress_safe_usingDict(
								reinterpret_cast<const char*>( raw.data( ) ),
								reinterpret_cast<char*>( blob_data.data( ) + produced ), length, int( output ),
								reinterpret_cast<const char*>( blob_data.data( ) + produced - dict ), int( dict ) );
							require( read == int( output ) );
							produced += output;
						}
					}
				}
				require( produced == total );
			}
			auto result = value( type( ), main, 0 );
			require( tp == types.size( ) );
			return result;
		}
	};
	inline json kv( view b )
	{
		return kv_reader{ }.parse( b );
	}
	struct field {
		std::string name;
		unsigned format{ }, offset{ }, index{ };
	};
	struct buffer {
		bytes data;
		unsigned count{ }, stride{ };
		std::vector<field> fields;
	};
	inline buffer decode( view data, unsigned n, unsigned stride, bool compressed, bool vertex, bool sequence = false )
	{
		require( n > 0 && n <= 2000000 && stride > 0 && stride <= 256 && size_t( n ) * stride <= 64 * 1024 * 1024 );
		buffer out;
		out.count = n;
		out.stride = stride;
		out.data.resize( size_t( n ) * stride );
		if ( !compressed )
		{
			require( data.size( ) == out.data.size( ) );
			std::copy( data.begin( ), data.end( ), out.data.begin( ) );
		}
		else
		{
			require( vertex ? ( stride % 4 == 0 ) : ( stride == 2 || stride == 4 ) );
			int rc = vertex		? meshopt_decodeVertexBuffer( out.data.data( ), n, stride, data.data( ), data.size( ) )
					 : sequence ? meshopt_decodeIndexSequence( out.data.data( ), n, stride, data.data( ), data.size( ) )
								: meshopt_decodeIndexBuffer( out.data.data( ), n, stride, data.data( ), data.size( ) );
			require( rc == 0 );
		}
		return out;
	}
	inline std::vector<buffer> vbib( view b, bool vertex )
	{
		auto offset = size_t( u32( b, vertex ? 0 : 8 ) ) + ( vertex ? 0 : 8 );
		auto count = u32( b, vertex ? 4 : 12 );
		require( count <= 128 );
		std::vector<buffer> result;
		for ( unsigned i = 0; i < count; ++i )
		{
			size_t p = offset + i * 24;
			auto n = u32( b, p ), s = u32( b, p + 4 ), ac = u32( b, p + 12 ), sz = u32( b, p + 20 );
			require( !( s & 0x8000000 ) );
			auto buf = decode( slice( b, p + 16 + u32( b, p + 16 ), sz ), n, s & 0x3ffffff,
							   sz < size_t( n ) * ( s & 0x3ffffff ), vertex );
			size_t total = buf.data.size( );
			for ( const auto& previous : result )
			{
				total += previous.data.size( );
			}
			require( total <= 128 * 1024 * 1024 );
			require( ac <= 64 );
			for ( unsigned j = 0; j < ac; ++j )
			{
				auto q = p + 8 + u32( b, p + 8 ) + j * 56;
				auto name = slice( b, q, 32 );
				size_t end = 0;
				while ( end < 32 && name[ end ] )
				{
					++end;
				}
				buf.fields.push_back( { std::string( reinterpret_cast<const char*>( name.data( ) ), end ),
										u32( b, q + 36 ), u32( b, q + 40 ), u32( b, q + 32 ) } );
			}
			result.push_back( std::move( buf ) );
		}
		return result;
	}
	inline buffer separate( const json& j, const std::vector<block>& blocks, bool vertex )
	{
		int i = j.at( "m_nBlockIndex" );
		require( i >= 0 && i < int( blocks.size( ) ) && !j.value( "m_bCompressedZSTD", false ) );
		auto b =
			decode( blocks[ i ].data, j.at( "m_nElementCount" ), j.at( "m_nElementSizeInBytes" ),
					j.value( "m_bMeshoptCompressed", false ), vertex, j.value( "m_bMeshoptIndexSequence", false ) );
		for ( const auto& f : j.value( "m_inputLayoutFields", json::array( ) ) )
		{
			b.fields.push_back( { f.at( "m_pSemanticName" ), f.at( "m_Format" ), f.at( "m_nOffset" ),
								  f.value( "m_nSemanticIndex", 0u ) } );
		}
		return b;
	}
	inline float half( uint16_t h )
	{
		unsigned e = ( h >> 10 ) & 31, m = h & 1023;
		float v = e == 0	? std::ldexp( float( m ), -24 )
				  : e == 31 ? std::numeric_limits<float>::infinity( )
							: std::ldexp( float( 1024 + m ), int( e ) - 25 );
		return h & 32768 ? -v : v;
	}
	struct vertex {
		float x{ }, y{ }, z{ }, u{ }, v{ };
		std::array<uint32_t, 4> bones{ };
		std::array<float, 4> weights{ 1, 0, 0, 0 };
		float nx{ }, ny{ }, nz{ }, tx{ }, ty{ }, tz{ }, tw{ 1 };
	};
	struct bone {
		std::string name;
		int parent{ -1 };
		std::array<float, 12> inverse_bind{ };
	};
	struct image {
		unsigned w{ }, h{ };
		bytes rgba;
		bool cutout{ }, translucent{ }, emissive{ }, hemi_octahedral{ };
	};
	// BC4 stores sixteen 3-bit indices following two unsigned endpoints.
	inline std::array<std::uint8_t, 16> decode_bc4( view block )
	{
		require( block.size( ) >= 8 );
		std::array<std::uint8_t, 8> values{ block[ 0 ], block[ 1 ] };
		if ( values[ 0 ] > values[ 1 ] )
			for ( int i = 2; i < 8; ++i ) values[ i ] = ( ( 8 - i ) * values[ 0 ] + ( i - 1 ) * values[ 1 ] ) / 7;
		else
		{
			for ( int i = 2; i < 6; ++i ) values[ i ] = ( ( 6 - i ) * values[ 0 ] + ( i - 1 ) * values[ 1 ] ) / 5;
			values[ 6 ] = 0; values[ 7 ] = 255;
		}
		std::uint64_t bits = 0;
		for ( int i = 0; i < 6; ++i ) bits |= std::uint64_t( block[ i + 2 ] ) << ( 8 * i );
		std::array<std::uint8_t, 16> result{ };
		for ( int i = 0; i < 16; ++i ) result[ i ] = values[ ( bits >> ( 3 * i ) ) & 7 ];
		return result;
	}
	inline image texture( const std::filesystem::path& root, const std::string& material, const char* slot = "g_tColor",
						  unsigned resolution = 1024 )
	{
		image out;
		std::array<float, 3> tint{ 1, 1, 1 };
		float opacity = 1;
		try
		{
			std::string name;
			if ( std::strcmp( slot, "$texture" ) == 0 )
			{
				name = material;
			}
			else
			{
				auto mat = file( root, material + "_c" );
				for ( const auto& block : blocks( mat ) )
				{
					if ( block.tag == "DATA" )
					{
						auto j = kv( block.data );
						const auto shader = j.value( "m_shaderName", std::string{ } );
						out.hemi_octahedral = shader == "csgo_weapon.vfx" || shader == "csgo_character.vfx";
						for ( const auto& flag : j.value( "m_intParams", json::array( ) ) )
						{
							if ( flag.value( "m_nValue", 0 ) != 0 )
							{
								auto n = flag.value( "m_name", "" );
								if ( n == "F_ALPHA_TEST" )
								{
									out.cutout = true;
								}
								else if ( n == "F_TRANSLUCENT" )
								{
									out.translucent = true;
								}
								else if ( n == "F_SELF_ILLUM" )
								{
									out.emissive = true;
								}
							}
						}
						for ( const auto& t : j.value( "m_textureParams", json::array( ) ) )
						{
							if ( t.value( "m_name", "" ) == slot )
							{
								name = t.at( "m_pValue" );
							}
						}
						for ( const auto& f : j.value( "m_floatParams", json::array( ) ) )
						{
							if ( f.value( "m_name", "" ) == "g_flOpacityScale" )
							{
								opacity = std::clamp( f.value( "m_flValue", 1.f ), 0.f, 1.f );
							}
						}
						for ( const auto& v : j.value( "m_vectorParams", json::array( ) ) )
						{
							if ( v.value( "m_name", "" ) == "g_vColorTint" )
							{
								auto c = v.at( "m_value" );
								for ( int i = 0; i < 3; ++i )
								{
									tint[ i ] = std::clamp( c.at( i ).get<float>( ), 0.f, 4.f );
								}
							}
						}
					}
				}
			}
			require( !name.empty( ) );
			auto tex = file( root, name + "_c" );
			auto bs = blocks( tex );
			view d;
			for ( auto& b : bs )
			{
				if ( b.tag == "DATA" )
				{
					d = b.data;
				}
			}
			require( !d.empty( ) );
			unsigned w = at<uint16_t>( d, 20 ), h = at<uint16_t>( d, 22 ), fmt = at<uint8_t>( d, 26 ),
					 mips = at<uint8_t>( d, 27 );
			require( w > 0 && h > 0 && w <= 16384 && h <= 16384 && mips > 0 && mips <= 16 );
			require( fmt == 1 || fmt == 2 || fmt == 4 || fmt == 20 || fmt == 21 || fmt == 27 || fmt == 28 );
			unsigned target = 0;
			while ( target + 1 < mips && ( std::max( w >> target, h >> target ) > resolution ) )
			{
				++target;
			}
			bool compressed = false;
			view sizes;
			auto ec = u32( d, 36 );
			require( ec <= 64 );
			size_t table = 32 + u32( d, 32 );
			for ( unsigned i = 0; i < ec; ++i )
			{
				size_t p = table + i * 12;
				if ( u32( d, p ) == 4 )
				{
					size_t q = p + 4 + u32( d, p + 4 );
					compressed = u32( d, q ) == 1;
					require( u32( d, q + 8 ) == mips );
					sizes = slice( d, q + 4 + u32( d, q + 4 ), mips * 4 );
				}
			}
			size_t cursor = u32( tex, 0 );
			bytes raw;
			for ( unsigned level = mips; level-- > target; )
			{
				unsigned mw = std::max( 1u, w >> level ), mh = std::max( 1u, h >> level );
				unsigned expected = ( fmt == 4 || fmt == 28 )
										? mw * mh * 4
										: ( ( mw + 3 ) / 4 ) * ( ( mh + 3 ) / 4 ) * ( fmt == 1 || fmt == 27 ? 8 : 16 );
				unsigned stored = compressed ? std::min( expected, u32( sizes, level * 4 ) ) : expected;
				auto part = slice( tex, cursor, stored );
				cursor += stored;
				if ( level == target )
				{
					raw = unpack( part, expected, stored < expected ? 1 : 0 );
					out.w = mw;
					out.h = mh;
				}
			}
			out.rgba.resize( size_t( out.w ) * out.h * 4 );
			if ( fmt == 4 || fmt == 28 )
			{
				out.rgba = std::move( raw );
				if ( fmt == 28 )
				{
					for ( size_t i = 0; i < out.rgba.size( ); i += 4 )
					{
						std::swap( out.rgba[ i ], out.rgba[ i + 2 ] );
					}
				}
			}
			else if ( fmt == 20 )
			{
				bc7::decode_image( raw.data( ), out.rgba.data( ), out.w, out.h );
			}
			else if ( fmt == 21 || fmt == 27 )
			{
				const unsigned stride = fmt == 21 ? 16 : 8;
				for ( unsigned by = 0; by < ( out.h + 3 ) / 4; ++by )
					for ( unsigned bx = 0; bx < ( out.w + 3 ) / 4; ++bx )
					{
						const auto offset = ( by * ( ( out.w + 3 ) / 4 ) + bx ) * stride;
						const auto red = decode_bc4( slice( raw, offset, 8 ) );
						const auto green = fmt == 21 ? decode_bc4( slice( raw, offset + 8, 8 ) ) : red;
						for ( unsigned k = 0; k < 16; ++k )
						{
							const auto x = bx * 4 + k % 4, y = by * 4 + k / 4;
							if ( x >= out.w || y >= out.h ) continue;
							auto* dst = out.rgba.data( ) + ( y * out.w + x ) * 4;
							dst[ 0 ] = red[ k ]; dst[ 1 ] = green[ k ]; dst[ 2 ] = fmt == 27 ? red[ k ] : 0; dst[ 3 ] = 255;
						}
					}
			}
			else
			{
				for ( unsigned by = 0; by < ( out.h + 3 ) / 4; ++by )
				{
					for ( unsigned bx = 0; bx < ( out.w + 3 ) / 4; ++bx )
					{
						size_t p = ( by * ( ( out.w + 3 ) / 4 ) + bx ) * ( fmt == 1 ? 8 : 16 ),
							   cp = p + ( fmt == 2 ? 8 : 0 );
						auto c0 = at<uint16_t>( raw, cp ), c1 = at<uint16_t>( raw, cp + 2 );
						unsigned char colors[ 4 ][ 4 ]{ };
						for ( int c = 0; c < 2; ++c )
						{
							auto rgb = c ? c1 : c0;
							colors[ c ][ 0 ] = ( ( rgb >> 11 ) & 31 ) * 255 / 31;
							colors[ c ][ 1 ] = ( ( rgb >> 5 ) & 63 ) * 255 / 63;
							colors[ c ][ 2 ] = ( rgb & 31 ) * 255 / 31;
							colors[ c ][ 3 ] = 255;
						}
						for ( int k = 0; k < 3; ++k )
						{
							if ( c0 > c1 || fmt == 2 )
							{
								colors[ 2 ][ k ] = ( 2 * colors[ 0 ][ k ] + colors[ 1 ][ k ] ) / 3;
								colors[ 3 ][ k ] = ( colors[ 0 ][ k ] + 2 * colors[ 1 ][ k ] ) / 3;
							}
							else
							{
								colors[ 2 ][ k ] = ( colors[ 0 ][ k ] + colors[ 1 ][ k ] ) / 2;
							}
						}
						colors[ 2 ][ 3 ] = 255;
						colors[ 3 ][ 3 ] = ( c0 > c1 || fmt == 2 ) ? 255 : 0;
						uint64_t alpha = 0;
						unsigned char av[ 8 ]{ };
						if ( fmt == 2 )
						{
							av[ 0 ] = raw[ p ];
							av[ 1 ] = raw[ p + 1 ];
							for ( int k = 0; k < 6; ++k )
							{
								alpha |= uint64_t( raw[ p + 2 + k ] ) << ( 8 * k );
							}
							if ( av[ 0 ] > av[ 1 ] )
							{
								for ( int k = 2; k < 8; ++k )
								{
									av[ k ] = ( ( 8 - k ) * av[ 0 ] + ( k - 1 ) * av[ 1 ] ) / 7;
								}
							}
							else
							{
								for ( int k = 2; k < 6; ++k )
								{
									av[ k ] = ( ( 6 - k ) * av[ 0 ] + ( k - 1 ) * av[ 1 ] ) / 5;
								}
								av[ 6 ] = 0;
								av[ 7 ] = 255;
							}
						}
						auto bits = u32( raw, cp + 4 );
						for ( unsigned k = 0; k < 16; ++k )
						{
							unsigned x = bx * 4 + k % 4, y = by * 4 + k / 4;
							if ( x >= out.w || y >= out.h )
							{
								continue;
							}
							auto dst = out.rgba.data( ) + ( y * out.w + x ) * 4;
							std::memcpy( dst, colors[ ( bits >> ( k * 2 ) ) & 3 ], 4 );
							if ( fmt == 2 )
							{
								dst[ 3 ] = av[ ( alpha >> ( k * 3 ) ) & 7 ];
							}
						}
					}
				}
			}
			if ( std::strcmp( slot, "g_tColor" ) == 0 )
			{
				for ( size_t i = 0; i < out.rgba.size( ); i += 4 )
				{
					for ( int c = 0; c < 3; ++c )
					{
						out.rgba[ i + c ] = uint8_t( std::clamp( out.rgba[ i + c ] * tint[ c ], 0.f, 255.f ) );
					}
					out.rgba[ i + 3 ] = uint8_t( out.rgba[ i + 3 ] * opacity );
				}
			}
		}
		catch ( ... )
		{
			out = { };
		}
		return out;
	}
	struct part {
		std::vector<vertex> vertices;
		std::vector<unsigned> indices;
		image color, normal, ao, metalness;
		std::vector<bone> bones;
		json model_skeleton;
		float front_x{ 1 }, front_y{ };
	};
	inline std::vector<part> mesh( const std::filesystem::path& root, const std::string& path, unsigned depth = 0 )
	{
		static thread_local std::unordered_map<std::string, image> materials;
		struct material_scope {
			std::unordered_map<std::string, image>* cache;
			~material_scope( )
			{
				if ( cache )
				{
					cache->clear( );
				}
			}
		} scope{ depth == 0 ? &materials : nullptr };
		if ( depth == 0 )
		{
			materials.clear( );
		}
		require( depth < 4 );
		auto data = file( root, path + "_c" );
		auto bs = blocks( data );
		std::vector<part> parts;
		std::vector<bone> orientation_bones;
		json control, model;
		for ( const auto& b : bs )
		{
			if ( b.tag == "CTRL" )
			{
				control = kv( b.data );
			}
			else if ( b.tag == "DATA" )
			{
				model = kv( b.data );
			}
		}

		auto lods = model.value( "m_refLODGroupMasks", json::array( ) );
		auto groups = model.value( "m_refMeshGroupMasks", json::array( ) );
		uint64_t enabled = model.value( "m_nDefaultMeshGroupMask", ~uint64_t{ } );
		std::vector<json> descriptions;
		auto body = [ & ]( const json& e ) {
			unsigned i = e.value( "m_nMeshIndex", e.value( "mesh_index", 0u ) );
			auto name = e.value( "m_Name", e.value( "name", std::string{ } ) );
			std::transform( name.begin( ), name.end( ), name.begin( ),
							[]( unsigned char c ) { return char( std::tolower( c ) ); } );
			if ( name == "arms" || name == "arm" || name == "hands" || name == "gloves" || name == "fps" ||
				 name == "sleeve" || name == "sleeves" || name.ends_with( "_arm" ) ||
				 name.find( "firstperson" ) != std::string::npos || name.ends_with( "_arms" ) )
			{
				return false;
			}
			return i >= groups.size( ) || ( groups[ i ].get<uint64_t>( ) & enabled ) != 0;
		};
		uint64_t all_lods = 0;
		if ( control.contains( "embedded_meshes" ) )
		{
			for ( const auto& e : control[ "embedded_meshes" ] )
			{
				if ( body( e ) )
				{
					unsigned i = e.value( "m_nMeshIndex", e.value( "mesh_index", 0u ) );
					all_lods |= i < lods.size( ) ? lods[ i ].get<uint64_t>( ) : 1;
					descriptions.push_back( e );
				}
			}
		}
		const uint64_t lod = all_lods & ( ~all_lods + 1 );
		size_t triangles = 0, total_vertices = 0;
		auto add = [ & ]( view metadata, view bufferdata, const json& desc ) {
			auto j = kv( metadata );
			std::vector<buffer> vbs, ibs;
			if ( desc.contains( "m_vertexBuffers" ) && !desc[ "m_vertexBuffers" ].empty( ) )
			{
				size_t decoded_bytes = 0;
				auto read_buffers = [ & ]( const json& list, bool vertex, std::vector<buffer>& out ) {
					require( list.size( ) <= 128 );
					for ( const auto& b : list )
					{
						decoded_bytes += uint64_t( b.at( "m_nElementCount" ).get<unsigned>( ) ) *
										 b.at( "m_nElementSizeInBytes" ).get<unsigned>( );
						require( decoded_bytes <= 128 * 1024 * 1024 );
						out.push_back( separate( b, bs, vertex ) );
					}
				};
				read_buffers( desc.at( "m_vertexBuffers" ), true, vbs );
				read_buffers( desc.at( "m_indexBuffers" ), false, ibs );
			}
			else
			{
				require( !bufferdata.empty( ) );
				vbs = vbib( bufferdata, true );
				ibs = vbib( bufferdata, false );
			}

			size_t buffer_bytes = 0;
			for ( auto& b : vbs )
			{
				buffer_bytes += b.data.size( );
			}
			for ( auto& b : ibs )
			{
				buffer_bytes += b.data.size( );
			}
			require( buffer_bytes <= 128 * 1024 * 1024 );
			for ( const auto& scene : j.at( "m_sceneObjects" ) )
			{
				for ( const auto& draw : scene.at( "m_drawCalls" ) )
				{
					if ( draw.value( "m_nPrimitiveType", "" ) != "RENDER_PRIM_TRIANGLES" )
					{
						continue;
					}
					unsigned vi = draw.at( "m_vertexBuffers" ).at( 0 ).at( "m_hBuffer" ),
							 ii = draw.at( "m_indexBuffer" ).at( "m_hBuffer" );
					require( vi < vbs.size( ) && ii < ibs.size( ) );
					auto& vb = vbs[ vi ];
					auto& ib = ibs[ ii ];
					require( ib.stride == 2 || ib.stride == 4 );
					field pos, uv;
					bool haspos = false, hasuv = false;
					for ( auto& f : vb.fields )
					{
						std::transform( f.name.begin( ), f.name.end( ), f.name.begin( ),
										[]( unsigned char c ) { return char( std::toupper( c ) ); } );
						if ( f.name == "POSITION" && f.index == 0 )
						{
							pos = f;
							haspos = true;
						}
						if ( f.name == "TEXCOORD" && f.index == 0 )
						{
							uv = f;
							hasuv = true;
						}
					}
					require( haspos && pos.format == 6 && pos.offset + 12 <= vb.stride );
					auto vo = draw.at( "m_vertexBuffers" ).at( 0 ).value( "m_nBindOffsetBytes", 0u ),
						 io = draw.at( "m_indexBuffer" ).value( "m_nBindOffsetBytes", 0u );
					part p;
					auto skeleton = j.value( "m_skeleton", json::object( ) );
					auto parents = skeleton.value( "m_boneParents", json::array( ) );
					for ( const auto& entry : skeleton.value( "m_bones", json::array( ) ) )
					{
						bone b;
						b.name = entry.value( "m_boneName", "" );
						auto matrix = entry.at( "m_invBindPose" );
						require( matrix.size( ) == 12 && p.bones.size( ) < 4096 );
						for ( int c = 0; c < 12; ++c )
						{
							b.inverse_bind[ c ] = matrix[ c ].get<float>( );
							require( std::isfinite( b.inverse_bind[ c ] ) );
						}
						if ( p.bones.size( ) < parents.size( ) )
						{
							b.parent = parents[ p.bones.size( ) ].get<int>( );
						}
						p.bones.push_back( std::move( b ) );
					}
					if ( orientation_bones.empty( ) )
					{
						orientation_bones = p.bones;
					}
					field ids, weights, normal;
					bool has_ids = false, has_weights = false, has_normal = false;
					for ( const auto& f : vb.fields )
					{
						if ( f.name == "NORMAL" && f.index == 0 )
						{
							normal = f;
							has_normal = true;
						}
						if ( f.name == "BLENDINDICES" && f.index == 0 )
						{
							ids = f;
							has_ids = true;
						}
						if ( f.name == "BLENDWEIGHT" && f.index == 0 )
						{
							weights = f;
							has_weights = true;
						}
					}
					const unsigned id_components =
						( ids.format == 36 || ids.format == 38 || ids.format == 50 || ids.format == 52 ) ? 2
						: ( ids.format == 42 || ids.format == 43 || ids.format == 57 || ids.format == 59 ||
							ids.format == 62 || ids.format == 64 )
							? 1
							: 4;
					const unsigned id_size = ( ids.format == 30 || ids.format == 32 || ids.format == 50 ||
											   ids.format == 52 || ids.format == 62 || ids.format == 64 )
												 ? 1
											 : ( ids.format == 12 || ids.format == 14 || ids.format == 36 ||
												 ids.format == 38 || ids.format == 57 || ids.format == 59 )
												 ? 2
												 : 4;
					if ( has_ids )
					{
						require( ( ( id_size == 1 || id_size == 2 ) || ids.format == 3 || ids.format == 4 ||
								   ids.format == 42 || ids.format == 43 ) &&
								 ids.offset + id_components * id_size <= vb.stride );
					}
					if ( has_weights )
					{
						require(
							( weights.format == 28 && weights.offset + 4 <= vb.stride ) ||
							( ( weights.format == 10 || weights.format == 11 ) && weights.offset + 8 <= vb.stride ) ||
							( weights.format == 2 && weights.offset + 16 <= vb.stride ) );
					}
					auto decode_vertex = [ & ]( unsigned i ) {
						size_t q = vo + size_t( i ) * vb.stride;
						vertex v;
						v.x = at<float>( vb.data, q + pos.offset );
						v.y = at<float>( vb.data, q + pos.offset + 4 );
						v.z = at<float>( vb.data, q + pos.offset + 8 );
						require( std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) &&
								 std::abs( v.x ) < 1e7f && std::abs( v.y ) < 1e7f && std::abs( v.z ) < 1e7f );
						if ( hasuv && uv.format == 34 && uv.offset + 4 <= vb.stride )
						{
							v.u = half( at<uint16_t>( vb.data, q + uv.offset ) );
							v.v = half( at<uint16_t>( vb.data, q + uv.offset + 2 ) );
						}
						else if ( hasuv && ( uv.format == 35 || uv.format == 37 ) && uv.offset + 4 <= vb.stride )
						{
							v.u = uv.format == 35 ? at<uint16_t>( vb.data, q + uv.offset ) / 65535.f
												  : std::max( -1.f, at<int16_t>( vb.data, q + uv.offset ) / 32767.f );
							v.v = uv.format == 35
									  ? at<uint16_t>( vb.data, q + uv.offset + 2 ) / 65535.f
									  : std::max( -1.f, at<int16_t>( vb.data, q + uv.offset + 2 ) / 32767.f );
						}
						else if ( hasuv && uv.format == 16 && uv.offset + 8 <= vb.stride )
						{
							v.u = at<float>( vb.data, q + uv.offset );
							v.v = at<float>( vb.data, q + uv.offset + 4 );
						}
						require( std::isfinite( v.u ) && std::isfinite( v.v ) && std::abs( v.u ) < 1e6f &&
								 std::abs( v.v ) < 1e6f );
						if ( has_normal && normal.format == 42 && normal.offset + 4 <= vb.stride )
						{
							auto packed = u32( vb.data, q + normal.offset );
							float x = ( ( packed >> 12 ) & 1023 ) / 1023.f * 2 - 1,
								  y = ( ( packed >> 22 ) & 1023 ) / 1023.f * 2 - 1,
								  z = 1 - std::abs( x ) - std::abs( y );
							float compensation = std::clamp( -z, 0.f, 1.f );
							x += x >= 0 ? -compensation : compensation;
							y += y >= 0 ? -compensation : compensation;
							auto n = DirectX::XMVector3Normalize( DirectX::XMVectorSet( x, y, z, 0 ) );
							v.nx = DirectX::XMVectorGetX( n );
							v.ny = DirectX::XMVectorGetY( n );
							v.nz = DirectX::XMVectorGetZ( n );
							float sign = v.nz >= 0 ? 1.f : -1.f, rcp = 1 / ( sign + v.nz );
							auto tangent = DirectX::XMVectorSet( 1 - sign * v.nx * v.nx * rcp,
																 -sign * v.nx * v.ny * rcp, -sign * v.nx, 0 );
							float angle = ( ( packed >> 1 ) & 2047 ) / 2047.f * 6.28318530718f;
							tangent = DirectX::XMVectorAdd(
								DirectX::XMVectorScale( tangent, std::cos( angle ) ),
								DirectX::XMVectorScale( DirectX::XMVector3Cross( n, tangent ), std::sin( angle ) ) );
							v.tx = DirectX::XMVectorGetX( tangent );
							v.ty = DirectX::XMVectorGetY( tangent );
							v.tz = DirectX::XMVectorGetZ( tangent );
							v.tw = ( packed & 1 ) ? 1.f : -1.f;
						}
						else if ( has_normal && normal.format == 6 && normal.offset + 12 <= vb.stride )
						{
							v.nx = at<float>( vb.data, q + normal.offset );
							v.ny = at<float>( vb.data, q + normal.offset + 4 );
							v.nz = at<float>( vb.data, q + normal.offset + 8 );
						}
						if ( has_ids )
						{
							for ( unsigned k = 0; k < 4; ++k )
							{
								v.bones[ k ] = k >= id_components ? 0
											   : id_size == 1	  ? at<uint8_t>( vb.data, q + ids.offset + k )
											   : id_size == 2	  ? at<uint16_t>( vb.data, q + ids.offset + k * 2 )
																  : at<uint32_t>( vb.data, q + ids.offset + k * 4 );
							}
						}
						if ( has_weights )
						{
							float total = 0;
							for ( unsigned k = 0; k < 4; ++k )
							{
								v.weights[ k ] =
									weights.format == 28 ? at<uint8_t>( vb.data, q + weights.offset + k ) / 255.f
									: weights.format == 11
										? at<uint16_t>( vb.data, q + weights.offset + k * 2 ) / 65535.f
									: weights.format == 10 ? half( at<uint16_t>( vb.data, q + weights.offset + k * 2 ) )
														   : at<float>( vb.data, q + weights.offset + k * 4 );
								require( std::isfinite( v.weights[ k ] ) && v.weights[ k ] >= 0.f );
								total += v.weights[ k ];
							}
							if ( total > 0 )
							{
								for ( auto& w : v.weights )
								{
									w /= total;
								}
							}
							else
							{
								v.weights = { 1, 0, 0, 0 };
							}
						}
						for ( unsigned k = 0; k < 4; ++k )
						{
							if ( v.weights[ k ] > 0 && !p.bones.empty( ) )
							{
								require( v.bones[ k ] < p.bones.size( ) );
							}
						}
						return v;
					};
					auto start = draw.value( "m_nStartIndex", 0u ), count = draw.at( "m_nIndexCount" ).get<unsigned>( ),
						 base = draw.value( "m_nBaseVertex", 0u );
					require( count % 3 == 0 && start <= ib.count && count <= ib.count - start );
					triangles += count / 3;
					require( triangles <= 500000 );
					std::vector<int> vertex_map( vb.count, -1 );
					p.indices.reserve( count );
					for ( unsigned i = 0; i < count; ++i )
					{
						size_t q = io + size_t( start + i ) * ib.stride;
						unsigned index = ib.stride == 2 ? at<uint16_t>( ib.data, q ) : u32( ib.data, q );
						require( index <= std::numeric_limits<unsigned>::max( ) - base && index + base < vb.count );
						auto& mapped = vertex_map[ index + base ];
						if ( mapped < 0 )
						{
							mapped = int( p.vertices.size( ) );
							p.vertices.push_back( decode_vertex( index + base ) );
						}
						p.indices.push_back( unsigned( mapped ) );
					}
					total_vertices += p.vertices.size( );
					require( total_vertices <= 1000000 );

					if ( p.bones.empty( ) )
					{
						for ( auto& v : p.vertices )
						{
							v.bones = { 0, 0, 0, 0 };
							v.weights = { 1, 0, 0, 0 };
						}
					}
					if ( !p.bones.empty( ) )
					{
						std::vector<bone> palette;
						std::vector<int> remap( p.bones.size( ), -1 );
						for ( auto& vertex : p.vertices )
						{
							for ( unsigned k = 0; k < 4; ++k )
							{
								if ( vertex.weights[ k ] <= 0 )
								{
									vertex.bones[ k ] = 0;
									continue;
								}
								auto original = vertex.bones[ k ];
								require( original < p.bones.size( ) );
								auto& mapped = remap[ original ];
								if ( mapped < 0 )
								{
									require( palette.size( ) < max_skin_bones );
									mapped = int( palette.size( ) );
									palette.push_back( p.bones[ original ] );
								}
								vertex.bones[ k ] = unsigned( mapped );
							}
						}
						p.bones = std::move( palette );
					}
					require( parts.size( ) < 128 );
					auto material = draw.value( "m_material", std::string{ } );
					auto cached = materials.find( material );
					if ( cached == materials.end( ) )
					{
						cached = materials.emplace( material, texture( root, material ) ).first;
					}
					p.color = cached->second;
					for ( auto slot : { "g_tNormal", "g_tAmbientOcclusion", "g_tMetalness" } )
					{
						auto key = material + "#" + slot;
						auto found = materials.find( key );
						if ( found == materials.end( ) )
						{
							found = materials.emplace( key, texture( root, material, slot, 512 ) ).first;
						}
						( std::strcmp( slot, "g_tNormal" ) == 0 ? p.normal :
						  std::strcmp( slot, "g_tAmbientOcclusion" ) == 0 ? p.ao : p.metalness ) = found->second;
					}
					parts.push_back( std::move( p ) );
				}
			}
		};
		for ( const auto& desc : descriptions )
		{
			unsigned mi = desc.value( "m_nMeshIndex", desc.value( "mesh_index", 0u ) );
			if ( mi < lods.size( ) && !( lods[ mi ].get<uint64_t>( ) & lod ) )
			{
				continue;
			}
			int i = desc.value( "m_nDataBlock", desc.value( "data_block", -1 ) );
			require( i >= 0 && i < int( bs.size( ) ) );
			int vb = desc.value( "m_nVBIBBlock", desc.value( "vbib_block", -1 ) );
			add( bs[ i ].data, vb >= 0 && vb < int( bs.size( ) ) ? bs[ vb ].data : view{ }, desc );
		}
		if ( descriptions.empty( ) && !control.contains( "embedded_meshes" ) )
		{
			view metadata, bufferdata;
			for ( const auto& b : bs )
			{
				if ( metadata.empty( ) &&
					 ( b.tag == "MDAT" || ( b.tag == "DATA" && model.value( "_class", "" ) == "CRenderMesh" ) ) )
				{
					metadata = b.data;
				}
				if ( bufferdata.empty( ) && ( b.tag == "MBUF" || b.tag == "VBIB" ) )
				{
					bufferdata = b.data;
				}
			}
			if ( !metadata.empty( ) )
			{
				add( metadata, bufferdata, json{ } );
			}
			else
			{
				auto refs = model.value( "m_refMeshes", json::array( ) );
				uint64_t available = 0;
				for ( size_t i = 0; i < refs.size( ); ++i )
				{
					if ( refs[ i ].is_string( ) &&
						 ( i >= groups.size( ) || ( groups[ i ].get<uint64_t>( ) & enabled ) ) )
					{
						available |= i < lods.size( ) ? lods[ i ].get<uint64_t>( ) : 1;
					}
				}
				auto chosen = available & ( ~available + 1 );
				for ( size_t i = 0; i < refs.size( ); ++i )
				{
					if ( refs[ i ].is_string( ) &&
						 ( i >= groups.size( ) || ( groups[ i ].get<uint64_t>( ) & enabled ) ) &&
						 ( i >= lods.size( ) || ( lods[ i ].get<uint64_t>( ) & chosen ) ) )
					{
						auto r = mesh( root, refs[ i ].get<std::string>( ), depth + 1 );
						parts.insert( parts.end( ), std::make_move_iterator( r.begin( ) ),
									  std::make_move_iterator( r.end( ) ) );
					}
				}
			}
		}
		require( !parts.empty( ) );
		if ( model.contains( "m_modelSkeleton" ) )
		{
			parts.front( ).model_skeleton = model.at( "m_modelSkeleton" );
		}

		auto& skeleton = orientation_bones;
		auto position = [ & ]( std::string name, DirectX::XMVECTOR& out ) {
			for ( const auto& b : skeleton )
			{
				if ( b.name == name )
				{
					DirectX::XMFLOAT4X4 m{ };
					for ( int r = 0; r < 3; ++r )
					{
						for ( int c = 0; c < 4; ++c )
						{
							m.m[ c ][ r ] = b.inverse_bind[ r * 4 + c ];
						}
					}
					m._44 = 1;
					auto world = DirectX::XMMatrixInverse( nullptr, DirectX::XMLoadFloat4x4( &m ) );
					out = world.r[ 3 ];
					return true;
				}
			}
			return false;
		};
		DirectX::XMVECTOR head, eye, left, right;
		float fx = 1, fy = 0;
		if ( position( "head_0", head ) && position( "eye_target", eye ) )
		{
			auto d = DirectX::XMVectorSubtract( eye, head );
			fx = DirectX::XMVectorGetX( d );
			fy = DirectX::XMVectorGetY( d );
		}
		else if ( position( "clavicle_L", left ) && position( "clavicle_R", right ) )
		{
			auto d = DirectX::XMVectorSubtract( left, right );
			fx = DirectX::XMVectorGetY( d );
			fy = -DirectX::XMVectorGetX( d );
		}
		auto length = std::hypot( fx, fy );
		if ( !orientation_bones.empty( ) && std::isfinite( length ) && length > 1e-4f )
		{
			for ( auto& p : parts )
			{
				p.front_x = fx / length;
				p.front_y = fy / length;
			}
		}
		return parts;
	}
	inline bytes render( std::vector<part> parts, unsigned width = model_thumbnail::width,
						 unsigned height = model_thumbnail::height )
	{
		require( width >= 32 && width <= 2048 && height >= 32 && height <= 2048 );

		float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;
		for ( auto& p : parts )
		{
			for ( auto& v : p.vertices )
			{
				float x = v.x * p.front_x + v.y * p.front_y, y = -v.x * p.front_y + v.y * p.front_x, z = v.z;
				v.x = -.20f * x + .9797959f * y;
				v.y = -z + .06f * ( .9797959f * x + .20f * y );
				v.z = .9797959f * x + .20f * y;
				minx = std::min( minx, v.x );
				maxx = std::max( maxx, v.x );
				miny = std::min( miny, v.y );
				maxy = std::max( maxy, v.y );
			}
		}
		require( maxx - minx > 1e-5f && maxy - miny > 1e-5f );
		float scale = std::min( ( width - 16 ) / ( maxx - minx ), ( height - 16 ) / ( maxy - miny ) );
		for ( auto& p : parts )
		{
			for ( auto& v : p.vertices )
			{
				v.x = ( v.x - ( minx + maxx ) * .5f ) * scale + width * .5f;
				v.y = ( v.y - ( miny + maxy ) * .5f ) * scale + height * .5f;
			}
		}
		bytes rgba( width * height * 4 );
		std::vector<float> depth( width * height, -1e30f );
		auto edge = []( const vertex& a, const vertex& b, float x, float y ) {
			return ( x - a.x ) * ( b.y - a.y ) - ( y - a.y ) * ( b.x - a.x );
		};
		std::stable_sort( parts.begin( ), parts.end( ),
						  []( const part& a, const part& b ) { return a.color.translucent < b.color.translucent; } );
		for ( auto& p : parts )
		{
			for ( size_t i = 0; i < p.indices.size( ); i += 3 )
			{
				auto a = p.vertices[ p.indices[ i ] ], b = p.vertices[ p.indices[ i + 1 ] ],
					 c = p.vertices[ p.indices[ i + 2 ] ];
				float area = edge( a, b, c.x, c.y );
				if ( std::abs( area ) < .0001f )
				{
					continue;
				}
				int x0 = std::max( 0, int( std::floor( std::min( { a.x, b.x, c.x } ) ) ) ),
					x1 = std::min( int( width ) - 1, int( std::ceil( std::max( { a.x, b.x, c.x } ) ) ) );
				int y0 = std::max( 0, int( std::floor( std::min( { a.y, b.y, c.y } ) ) ) ),
					y1 = std::min( int( height ) - 1, int( std::ceil( std::max( { a.y, b.y, c.y } ) ) ) );
				float nx = ( b.y - a.y ) * ( c.z - a.z ) - ( b.z - a.z ) * ( c.y - a.y ),
					  ny = ( b.z - a.z ) * ( c.x - a.x ) - ( b.x - a.x ) * ( c.z - a.z ),
					  nz = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x );
				float norm = std::sqrt( nx * nx + ny * ny + nz * nz );
				float light = norm > 0 ? .72f + .28f * std::abs( nz ) / norm : 1.f;
				for ( int y = y0; y <= y1; ++y )
				{
					for ( int x = x0; x <= x1; ++x )
					{
						float wa = edge( b, c, x + .5f, y + .5f ) / area, wb = edge( c, a, x + .5f, y + .5f ) / area,
							  wc = 1 - wa - wb;
						if ( wa < 0 || wb < 0 || wc < 0 )
						{
							continue;
						}
						float z = wa * a.z + wb * b.z + wc * c.z;
						size_t dest = ( y * width + x );
						if ( z <= depth[ dest ] )
						{
							continue;
						}
						unsigned char color[ 4 ]{ 190, 195, 210, 255 };
						if ( !p.color.rgba.empty( ) )
						{
							float u = wa * a.u + wb * b.u + wc * c.u, v = wa * a.v + wb * b.v + wc * c.v;
							unsigned tx = std::min( p.color.w - 1, unsigned( ( u - std::floor( u ) ) * p.color.w ) ),
									 ty = std::min( p.color.h - 1, unsigned( ( v - std::floor( v ) ) * p.color.h ) );
							std::memcpy( color, p.color.rgba.data( ) + ( ty * p.color.w + tx ) * 4, 4 );
						}
						if ( ( p.color.cutout && color[ 3 ] < 100 ) || color[ 3 ] < 2 )
						{
							continue;
						}
						if ( !p.color.translucent )
						{
							depth[ dest ] = z;
							for ( int k = 0; k < 3; ++k )
							{
								rgba[ dest * 4 + k ] = uint8_t( color[ k ] * ( p.color.emissive ? 1 : light ) );
							}
							rgba[ dest * 4 + 3 ] = 255;
						}
						else
						{
							float a = color[ 3 ] / 255.f, old = rgba[ dest * 4 + 3 ] / 255.f,
								  total = a + old * ( 1 - a );
							for ( int k = 0; k < 3; ++k )
							{
								rgba[ dest * 4 + k ] = uint8_t( ( color[ k ] * ( p.color.emissive ? 1 : light ) * a +
																  rgba[ dest * 4 + k ] * old * ( 1 - a ) ) /
																total );
							}
							rgba[ dest * 4 + 3 ] = uint8_t( total * 255 );
						}
					}
				}
			}
		}
		require( std::any_of( rgba.begin( ), rgba.end( ), []( auto c ) { return c != 0; } ) );
		return rgba;
	}
	inline bytes load( const std::filesystem::path& root, const std::string& path, bool inspection = false )
	{
		return render( mesh( root, path ), inspection ? inspect_width : width, inspection ? inspect_height : height );
	}
} // namespace model_thumbnail
