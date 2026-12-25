#include <pch/platform.hpp>
#include <core/resources/fonts/inter.hpp>
#include <core/resources/fonts/pixel7.hpp>
#include <core/rendering/rendering.hpp>
#include <fstream>
#include <vector>

namespace rendering {

	namespace {
		bool load_font_file( const char* path, std::vector<std::byte>& out )
		{
			std::ifstream file( path, std::ios::binary | std::ios::ate );
			if ( !file.is_open( ) )
			{
				return false;
			}
			const auto size = file.tellg( );
			if ( size <= 0 || size > 32 * 1024 * 1024 )
			{
				return false;
			}
			out.resize( static_cast<std::size_t>( size ) );
			file.seekg( 0, std::ios::beg );
			return static_cast<bool>( file.read( reinterpret_cast<char*>( out.data( ) ), size ) );
		}

		void compute_baseline( fonts::family_t& family )
		{
			for ( auto& font : family.sizes )
			{
				if ( !font )
				{
					continue;
				}

				const auto& cap = font->get( U'H' );
				font->baseline_offset = std::round( ( font->line_height - cap.height ) * .5f -
													( std::floor( font->ascent ) - cap.bearing_y ) );
			}
		}
	} // namespace

	void fonts::initialize( )
	{
		this->load_family( this->inter_medium, std::as_bytes( std::span{ resources::fonts::inter::regular } ),
						   { 13.0f, 16.0f, 20.0f } );
		this->load_family( this->inter_bold, std::as_bytes( std::span{ resources::fonts::inter::bold } ),
						   { 13.0f, 16.0f, 20.0f } );

		compute_baseline( this->inter_medium );
		compute_baseline( this->inter_bold );

		this->load_family( this->smallest_pixel7, std::as_bytes( std::span{ resources::fonts::pixel7::smallest } ),
						   { 9.0f, 10.5f, 14.0f } );

		constexpr const char* mono_regular_paths[]{
			"/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Regular.ttf",
			"/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
			"/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
			"/usr/share/fonts/noto/NotoSansMono-Regular.ttf",
			"/usr/share/fonts/TTF/MapleMono-NF-CN-Regular.ttf",
		};
		constexpr const char* mono_bold_paths[]{
			"/usr/share/fonts/TTF/JetBrainsMonoNerdFont-Bold.ttf",
			"/usr/share/fonts/Adwaita/AdwaitaMono-Bold.ttf",
			"/usr/share/fonts/liberation/LiberationMono-Bold.ttf",
			"/usr/share/fonts/noto/NotoSansMono-Bold.ttf",
			"/usr/share/fonts/TTF/MapleMono-NF-CN-Bold.ttf",
		};

		std::vector<std::byte> mono_buf;
		bool loaded_mono = false;
		for ( const char* p : mono_regular_paths )
		{
			if ( load_font_file( p, mono_buf ) )
			{
				this->load_family( this->mono, mono_buf, { 11.0f, 13.5f, 18.0f } );
				compute_baseline( this->mono );
				loaded_mono = ( this->mono[ size::normal ] != nullptr );
				if ( loaded_mono ) break;
			}
		}
		if ( !loaded_mono )
		{
			this->mono = this->inter_medium;
		}

		bool loaded_mono_bold = false;
		for ( const char* p : mono_bold_paths )
		{
			if ( load_font_file( p, mono_buf ) )
			{
				this->load_family( this->mono_bold, mono_buf, { 11.0f, 13.5f, 18.0f } );
				compute_baseline( this->mono_bold );
				loaded_mono_bold = ( this->mono_bold[ size::normal ] != nullptr );
				if ( loaded_mono_bold ) break;
			}
		}
		if ( !loaded_mono_bold )
		{
			this->mono_bold = this->mono;
		}
	}

	void fonts::load_family( family_t& family, std::span<const std::byte> data, const std::array<float, static_cast<std::size_t>( size::count )>& sizes )
	{
		for ( auto i = 0ull; i < sizes.size( ); ++i )
		{
			family.sizes[ i ] = xdraw::load_font( data, sizes[ i ] );
		}
	}

} // namespace rendering
