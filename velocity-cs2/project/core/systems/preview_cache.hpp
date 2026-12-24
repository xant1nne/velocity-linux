
// ================================================================================
// ##################################################
// # Bot: t.me/imguisource_bot
// # Main: t.me/ImGui_Source_FIXNEY (ImGui Source)
// # Two: t.me/il2cpp_src (shit src 🧨)
// ##################################################
// ================================================================================

#pragma once

#include <lz4.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>
#include <unistd.h>

namespace native_preview::preview_cache {

	using bytes = std::vector<unsigned char>;
	inline constexpr std::uint32_t magic = 0x56504348;
	inline constexpr std::uint32_t version = 1;
	inline constexpr std::uint64_t max_pixel_bytes = 16 * 1024 * 1024;
	inline constexpr std::uint64_t disk_budget = 512ull * 1024 * 1024;

	struct header {
		std::uint32_t magic{ preview_cache::magic }, format{ version }, width{}, height{}, size{};
		std::uint64_t checksum{};
	};

	inline std::uint64_t hash_bytes( const void* data, std::size_t size, std::uint64_t hash = 14695981039346656037ull )
	{
		const auto* p = static_cast<const unsigned char*>( data );
		for ( std::size_t i = 0; i < size; ++i )
		{
			hash ^= p[ i ];
			hash *= 1099511628211ull;
		}

		return hash;
	}

	inline std::filesystem::path directory( )
	{
		if ( const auto* path = std::getenv( "XDG_CACHE_HOME" ); path && *path && std::filesystem::path( path ).is_absolute( ) )
		{
			return std::filesystem::path( path ) / "velocity" / "model-previews-v1";
		}
		if ( const auto* path = std::getenv( "HOME" ); path && *path && std::filesystem::path( path ).is_absolute( ) )
		{
			return std::filesystem::path( path ) / ".cache/velocity/model-previews-v1";
		}

		std::error_code error;
		const auto temp = std::filesystem::temp_directory_path( error );
		return error ? std::filesystem::path{} : temp / ( "velocity-model-previews-" + std::to_string( getuid( ) ) ) / "v1";
	}

	inline std::optional<std::filesystem::path> path_for( const std::filesystem::path& cache_root, const std::filesystem::path& game_root, const std::string& model, unsigned width, unsigned height )
	{
		const auto relative = std::filesystem::path( model );
		if ( cache_root.empty( ) || game_root.empty( ) || relative.is_absolute( ) || !model.ends_with( ".vmdl" ) || !width || !height )
		{
			return {};
		}

		for ( const auto& part : relative )
		{
			if ( part == ".." )
			{
				return {};
			}
		}

		const auto package = game_root / "pak01_dir.vpk";
		auto source = game_root / ( model + "_c" );
		std::error_code error;
		if ( !std::filesystem::is_regular_file( source, error ) )
		{
			source = package;
			if ( !std::filesystem::is_regular_file( source, error ) )
			{
				return {};
			}
		}

		const auto size = std::filesystem::file_size( source, error );
		if ( error )
		{
			return {};
		}

		const auto modified = std::filesystem::last_write_time( source, error );
		if ( error )
		{
			return {};
		}

		auto hash = hash_bytes( model.data( ), model.size( ) );
		const auto root = game_root.lexically_normal( ).generic_string( );
		hash = hash_bytes( root.data( ), root.size( ), hash );
		const auto ticks = modified.time_since_epoch( ).count( );
		hash = hash_bytes( &size, sizeof( size ), hash );
		hash = hash_bytes( &ticks, sizeof( ticks ), hash );

		if ( source != package && std::filesystem::is_regular_file( package, error ) )
		{
			const auto package_size = std::filesystem::file_size( package, error );
			if ( error )
			{
				return {};
			}

			const auto package_time = std::filesystem::last_write_time( package, error );
			if ( error )
			{
				return {};
			}

			const auto package_ticks = package_time.time_since_epoch( ).count( );
			hash = hash_bytes( &package_size, sizeof( package_size ), hash );
			hash = hash_bytes( &package_ticks, sizeof( package_ticks ), hash );
		}

		hash = hash_bytes( &version, sizeof( version ), hash );
		hash = hash_bytes( &width, sizeof( width ), hash );
		hash = hash_bytes( &height, sizeof( height ), hash );
		return cache_root / ( std::to_string( hash ) + ".lz4" );
	}

	inline std::size_t pixel_bytes( unsigned width, unsigned height )
	{
		const auto pixels = std::uint64_t( width ) * height;
		return pixels <= max_pixel_bytes / 4 ? static_cast<std::size_t>( pixels * 4 ) : 0;
	}

	inline std::optional<bytes> read( const std::filesystem::path& path, unsigned width, unsigned height )
	{
		const auto raw_size = pixel_bytes( width, height );
		if ( !raw_size )
		{
			return {};
		}

		std::ifstream file( path, std::ios::binary | std::ios::ate );
		if ( !file )
		{
			return {};
		}

		const auto length = file.tellg( );
		const auto max_length = sizeof( header ) + LZ4_compressBound( static_cast<int>( raw_size ) );
		if ( length < std::streamoff( sizeof( header ) ) || length > std::streamoff( max_length ) )
		{
			return {};
		}

		header h{};
		file.seekg( 0 );
		file.read( reinterpret_cast<char*>( &h ), sizeof( h ) );
		if ( !file || h.magic != magic || h.format != version || h.width != width || h.height != height || !h.size ||
			 h.size != std::uint64_t( length ) - sizeof( h ) )
		{
			return {};
		}

		bytes compressed( h.size );
		file.read( reinterpret_cast<char*>( compressed.data( ) ), compressed.size( ) );
		if ( !file )
		{
			return {};
		}

		bytes pixels( raw_size );
		const auto decoded = LZ4_decompress_safe( reinterpret_cast<const char*>( compressed.data( ) ),
			reinterpret_cast<char*>( pixels.data( ) ), static_cast<int>( compressed.size( ) ), static_cast<int>( raw_size ) );
		if ( decoded != static_cast<int>( raw_size ) || hash_bytes( pixels.data( ), pixels.size( ) ) != h.checksum )
		{
			return {};
		}

		std::error_code error;
		std::filesystem::last_write_time( path, std::filesystem::file_time_type::clock::now( ), error );
		return pixels;
	}

	inline void trim( const std::filesystem::path& root )
	{
		static std::atomic<unsigned> writes{};
		if ( writes.fetch_add( 1, std::memory_order_relaxed ) % 32 != 0 )
		{
			return;
		}

		struct item {
			std::filesystem::path path;
			std::filesystem::file_time_type time;
			std::uint64_t size;
		};

		std::vector<item> files;
		std::uint64_t total{};
		std::error_code error;
		for ( std::filesystem::directory_iterator it( root, error ), end; !error && it != end; it.increment( error ) )
		{
			std::error_code stat_error;
			if ( it->path( ).extension( ) != ".lz4" || !it->is_regular_file( stat_error ) )
			{
				continue;
			}

			const auto size = it->file_size( stat_error );
			if ( stat_error )
			{
				continue;
			}

			const auto time = it->last_write_time( stat_error );
			if ( !stat_error )
			{
				files.push_back( { it->path( ), time, size } );
				total += size;
			}
		}

		if ( error || total <= disk_budget )
		{
			return;
		}

		std::sort( files.begin( ), files.end( ), []( const auto& a, const auto& b ) { return a.time < b.time; } );
		for ( const auto& file : files )
		{
			if ( total <= disk_budget )
			{
				break;
			}
			if ( std::filesystem::remove( file.path, error ) )
			{
				total -= file.size;
			}
		}
	}

	inline void write( const std::filesystem::path& path, unsigned width, unsigned height, const bytes& pixels )
	{
		const auto raw_size = pixel_bytes( width, height );
		if ( !raw_size || pixels.size( ) != raw_size )
		{
			return;
		}

		bytes compressed( LZ4_compressBound( static_cast<int>( raw_size ) ) );
		const auto count = LZ4_compress_default( reinterpret_cast<const char*>( pixels.data( ) ),
			reinterpret_cast<char*>( compressed.data( ) ), static_cast<int>( raw_size ), static_cast<int>( compressed.size( ) ) );
		if ( count <= 0 )
		{
			return;
		}

		header h{};
		h.width = width;
		h.height = height;
		h.size = count;
		h.checksum = hash_bytes( pixels.data( ), raw_size );

		std::error_code error;
		std::filesystem::create_directories( path.parent_path( ), error );
		if ( error )
		{
			return;
		}

		auto temp = path.string( ) + ".tmp.XXXXXX";
		const auto descriptor = mkstemp( temp.data( ) );
		if ( descriptor < 0 )
		{
			return;
		}

		if ( auto* file = fdopen( descriptor, "wb" ) )
		{
			const auto written = std::fwrite( &h, sizeof( h ), 1, file ) == 1 &&
				std::fwrite( compressed.data( ), 1, h.size, file ) == h.size;
			const auto closed = std::fclose( file ) == 0;
			if ( written && closed && std::rename( temp.c_str( ), path.c_str( ) ) == 0 )
			{
				trim( path.parent_path( ) );
				return;
			}
		}
		else
		{
			close( descriptor );
		}

		std::remove( temp.c_str( ) );
	}

}
