
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#include <pch/platform.hpp>
#include <core/resources/fonts/inter.hpp>
#include <core/resources/fonts/pixel7.hpp>
#include <core/rendering/rendering.hpp>

namespace rendering {

	void fonts::initialize( )
	{
		this->load_family( this->inter_medium, std::as_bytes( std::span{ resources::fonts::inter::regular } ),
						   { 13.0f, 16.0f, 20.0f } );
		this->load_family( this->inter_bold, std::as_bytes( std::span{ resources::fonts::inter::bold } ),
						   { 13.0f, 16.0f, 20.0f } );

		for ( auto* family : { &this->inter_medium, &this->inter_bold } )
		{
			for ( auto& font : family->sizes )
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

		this->load_family( this->smallest_pixel7, std::as_bytes( std::span{ resources::fonts::pixel7::smallest } ),
						   { 9.0f, 10.5f, 14.0f } );
	}

	void fonts::load_family( family_t& family, std::span<const std::byte> data, const std::array<float, static_cast<std::size_t>( size::count )>& sizes )
	{
		for ( auto i = 0ull; i < sizes.size( ); ++i )
		{
			family.sizes[ i ] = xdraw::load_font( data, sizes[ i ] );
		}
	}

} // namespace rendering
