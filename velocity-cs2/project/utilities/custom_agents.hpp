
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once

#include <utilities/game_path.hpp>
#include <utilities/utf8_text.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>
#include <atomic>
#include <memory>
#include <utilities/threadpool/threadpool.hpp>

namespace custom_agents {

	struct model {
		std::string path;
		std::string name;
		std::string folder;
		std::string preview;
		std::string search;
		std::string image_inventory;
		bool operator==( const model& ) const = default;
	};

	inline std::string utf8( const std::filesystem::path& path )
	{
		const auto text = path.generic_u8string( );
		return { reinterpret_cast<const char*>( text.data( ) ), text.size( ) };
	}

	inline std::string lower( std::string text )
	{
		return utf8_text::lower( text );
	}

	inline bool is_arm_model( const std::string& resource )
	{
		auto path = lower( resource );
		for ( auto& c : path )
		{
			if ( c == '\\' )
			{
				c = '/';
			}
		}
		const auto dot = path.rfind( '.' );
		if ( dot != std::string::npos )
		{
			path.resize( dot );
		}
		std::size_t begin = 0;
		while ( begin < path.size( ) )
		{
			const auto end = path.find_first_of( "/_- .", begin );
			const auto token = path.substr( begin, end == std::string::npos ? end : end - begin );
			if ( token == "arms" || token == "arm" || token == "hands" || token == "hand" || token == "gloves" ||
				 token == "sleeve" || token == "sleeves" || token == "fps" || token == "viewmodel" ||
				 token == "firstperson" )
			{
				return true;
			}
			for ( const auto prefix : { "arm", "arms", "hands", "sleeves" } )
			{
				const auto n = std::strlen( prefix );
				if ( token.size( ) > n && token.starts_with( prefix ) &&
					 std::all_of( token.begin( ) + n, token.end( ),
								  []( unsigned char c ) { return c >= '0' && c <= '9'; } ) )
				{
					return true;
				}
			}
			if ( end == std::string::npos )
			{
				break;
			}
			begin = end + 1;
		}
		return false;
	}

	inline constexpr std::array<const char*, 1> model_roots{ "characters/models" };

	inline bool available( const std::string& path )
	{
		const auto supported = std::any_of( model_roots.begin( ), model_roots.end( ), [ & ]( const char* root ) {
			return path.starts_with( std::string{ root } + "/" );
		} );
		if ( !supported || lower( std::filesystem::path( path ).extension( ).string( ) ) != ".vmdl" )
		{
			return false;
		}
		const auto relative = std::filesystem::path( path );
		for ( const auto& part : relative )
		{
			if ( part == ".." )
			{
				return false;
			}
		}
		const auto directory = game_path::csgo_directory( );
		if ( !directory )
		{
			return false;
		}
		std::error_code error;
		const auto root = std::filesystem::weakly_canonical( *directory / "characters/models", error );
		if ( error )
		{
			return false;
		}
		const auto file = std::filesystem::weakly_canonical( *directory / std::filesystem::path( path + "_c" ), error );
		if ( error )
		{
			return false;
		}
		const auto inside = std::filesystem::relative( file, root, error );
		if ( error || inside.empty( ) || inside.is_absolute( ) )
		{
			return false;
		}
		for ( const auto& part : inside )
		{
			if ( part == ".." )
			{
				return false;
			}
		}
		return std::filesystem::is_regular_file( file, error ) && !error;
	}

	using catalog = std::vector<model>;
	inline std::atomic<std::shared_ptr<const catalog>> snapshot{ std::make_shared<const catalog>( ) };
	inline std::atomic_bool scanning{ };
	inline threadpool::job scan_job;
	inline void wait( )
	{
		if ( scan_job )
		{
			scan_job.wait( );
		}
	}
	inline std::atomic<std::uint64_t> next_scan{ };

	inline catalog scan( )
	{
		std::vector<model> found;
		const auto directory = game_path::csgo_directory( );
		if ( directory )
		{
			for ( const auto root_name : model_roots )
			{
				std::error_code error;
				const auto root = *directory / root_name;
				std::filesystem::recursive_directory_iterator it(
					root, std::filesystem::directory_options::skip_permission_denied, error ),
					end;
				while ( !error && it != end )
				{
					const auto& entry = *it;
					if ( !entry.is_symlink( error ) && !error && entry.is_regular_file( error ) && !error &&
						 lower( entry.path( ).extension( ).string( ) ) == ".vmdl_c" &&
						 !is_arm_model( utf8( entry.path( ).lexically_relative( *directory ) ) ) )
					{
						const auto relative = entry.path( ).lexically_relative( *directory );
						auto path = utf8( relative );
						path.resize( path.size( ) - 2 );
						model item{ path, utf8( relative.stem( ) ), utf8( relative.parent_path( ) ) };
						item.search = lower( item.path );
						const auto stem = path.substr( 0, path.size( ) - 5 );
						const auto folder = utf8( relative.parent_path( ) );

						const std::array candidates{ stem + "_preview_png.vtex_c",
													 stem + "_preview.vtex_c",
													 stem + "_png.vtex_c",
													 folder + "/preview_png.vtex_c",
													 folder + "/preview.vtex_c",
													 "panorama/images/" + stem + "_png.vtex_c",
													 "panorama/images/econ/characters/" + item.name + "_png.vtex_c" };
						for ( const auto& candidate : candidates )
						{
							std::error_code preview_error;
							if ( std::filesystem::is_regular_file( *directory / std::filesystem::path( candidate ),
																   preview_error ) &&
								 !preview_error )
							{
								item.preview = candidate;
								break;
							}
						}
						found.push_back( std::move( item ) );
					}
					if ( error )
					{
						break;
					}
					it.increment( error );
				}
			}
		}
		std::sort( found.begin( ), found.end( ), []( const model& a, const model& b ) {
			if ( a.preview.empty( ) != b.preview.empty( ) )
			{
				return !a.preview.empty( );
			}
			return a.path < b.path;
		} );
		return found;
	}

	inline std::shared_ptr<const catalog> list( )
	{
		const auto now = game_path::ticks( );
		if ( now >= next_scan.load( std::memory_order_relaxed ) && !scanning.exchange( true ) )
		{
			next_scan.store( now + 2000, std::memory_order_relaxed );
			scan_job = threadpool::run(
				[] {
					try
					{
						auto found = scan( );
						const auto previous = snapshot.load( );

						if ( found != *previous )
						{
							snapshot.store( std::make_shared<const catalog>( std::move( found ) ) );
						}
					}
					catch ( ... )
					{
					}
					scanning.store( false );
				},
				threadpool::job_priority::low );
			if ( !scan_job )
			{
				scanning.store( false );
			}
		}
		return snapshot.load( );
	}
} // namespace custom_agents
