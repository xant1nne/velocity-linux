#include <external/xdraw/xdraw.hpp>
#include <external/xdraw/blur.hpp>
#include <external/xdraw/glow.hpp>
#include <ft2build.h>
#include FT_FREETYPE_H
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include <external/nanosvg/nanosvg.h>
#include <external/nanosvg/nanosvgrast.h>
#define STB_IMAGE_IMPLEMENTATION
#include <external/stb_image.h>
#include <core/resources/fonts/inter.hpp>
#include <core/resources/fonts/icons.hpp>
namespace xdraw {
	namespace detail {
		struct state {
			draw_list lists[ 3 ], glow_lists[ 3 ];
			std::vector<std::unique_ptr<font>> fonts;
			std::vector<font*> font_stack;
			font* primary_font{ };
			std::shared_ptr<texture> white_srv;
			int width{ }, height{ };
			bool blur_needed{ };
			float dt{ 1.f / 60 }, fps{ 60 };
			std::chrono::steady_clock::time_point last_time = std::chrono::steady_clock::now( );
		} g;
		static char32_t decode_utf8( const char*& p, const char* end )
		{
			if ( p >= end )
			{
				return 0;
			}

			auto b = static_cast<std::uint8_t>( *p );
			char32_t cp;
			int extra;

			if ( b < 0x80 )
			{
				cp = b;
				extra = 0;
			}
			else if ( b < 0xc0 )
			{
				++p;
				return 0xfffd;
			}
			else if ( b < 0xe0 )
			{
				cp = b & 0x1f;
				extra = 1;
			}
			else if ( b < 0xf0 )
			{
				cp = b & 0x0f;
				extra = 2;
			}
			else if ( b < 0xf8 )
			{
				cp = b & 0x07;
				extra = 3;
			}
			else
			{
				++p;
				return 0xfffd;
			}

			++p;

			for ( auto i = 0; i < extra; ++i )
			{
				if ( p >= end )
				{
					return 0xfffd;
				}

				auto cont = static_cast<std::uint8_t>( *p );

				if ( ( cont & 0xc0 ) != 0x80 )
				{
					return 0xfffd;
				}

				cp = ( cp << 6 ) | ( cont & 0x3f );
				++p;
			}

			return cp;
		}

	} // namespace detail
	font::~font( )
	{
		if ( this->ft_face )
		{
			FT_Done_Face( static_cast<FT_Face>( this->ft_face ) );
		}

		if ( this->ft_library )
		{
			FT_Done_FreeType( static_cast<FT_Library>( this->ft_library ) );
		}
	}

	bool font::has_glyph( char32_t cp ) const
	{
		if ( !this->ft_face )
		{
			return false;
		}

		return FT_Get_Char_Index( static_cast<FT_Face>( this->ft_face ), cp ) != 0;
	}

	const glyph& font::get( char32_t cp )
	{
		const auto it = this->glyph_cache.find( cp );
		if ( it != this->glyph_cache.end( ) )
		{
			return it->second;
		}

		if ( this->rasterize( cp ) )
		{
			return this->glyph_cache[ cp ];
		}

		return this->missing_glyph;
	}

	std::pair<font*, const glyph*> font::resolve( char32_t cp )
	{
		const auto it = this->glyph_cache.find( cp );
		if ( it != this->glyph_cache.end( ) )
		{
			return { this, &it->second };
		}

		if ( this->has_glyph( cp ) )
		{
			if ( this->rasterize( cp ) )
			{
				return { this, &this->glyph_cache[ cp ] };
			}
		}

		if ( this->fallback )
		{
			return this->fallback->resolve( cp );
		}

		return { this, &this->missing_glyph };
	}

	std::pair<float, float> font::measure( std::string_view str )
	{
		auto w{ 0.0f };
		auto h{ 0.0f };
		auto line_w{ 0.0f };

		const char* p = str.data( );
		const char* end = p + str.size( );

		while ( p < end )
		{
			const auto cp = detail::decode_utf8( p, end );
			if ( cp == U'\n' )
			{
				w = std::max( w, line_w );
				h += this->line_height;
				line_w = 0.0f;
				continue;
			}

			if ( cp < 32 )
			{
				continue;
			}

			auto [ owner, gl ] = this->resolve( cp );
			line_w += gl->advance;
		}

		w = std::max( w, line_w );

		if ( line_w > 0.0f || h == 0.0f )
		{
			h += this->line_height;
		}

		return { std::ceil( w ), h };
	}

	void font::flush_atlas( )
	{
		if ( atlas_dirty && atlas_srv )
		{
			update_texture( *atlas_srv, atlas_bitmap.data( ), atlas_w, atlas_h );
			atlas_dirty = false;
		}
	}
	bool font::rasterize( char32_t cp )
	{
		auto face = static_cast<FT_Face>( this->ft_face );
		if ( !face )
		{
			return false;
		}

		if ( FT_Load_Char( face, cp, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL | FT_LOAD_FORCE_AUTOHINT ) != 0 )
		{
			return false;
		}

		auto& slot = face->glyph;
		auto& bmp = slot->bitmap;
		const auto gw = static_cast<int>( bmp.width );
		const auto gh = static_cast<int>( bmp.rows );

		if ( this->pen_x + gw + 1 > this->atlas_w )
		{
			this->pen_x = 1;
			this->pen_y += row_h + 1;
			this->row_h = 0;
		}

		if ( this->pen_y + gh + 1 > this->atlas_h )
		{
			glyph gl{ };
			gl.advance = static_cast<float>( slot->advance.x ) / 64.0f;
			this->glyph_cache[ cp ] = gl;
			return true;
		}

		for ( int y = 0; y < gh; ++y )
		{
			for ( int x = 0; x < gw; ++x )
			{
				const auto dst =
					static_cast<std::size_t>( ( this->pen_y + y ) * this->atlas_w + ( this->pen_x + x ) ) * 4;
				this->atlas_bitmap[ dst + 0 ] = 255;
				this->atlas_bitmap[ dst + 1 ] = 255;
				this->atlas_bitmap[ dst + 2 ] = 255;
				this->atlas_bitmap[ dst + 3 ] = bmp.buffer[ y * bmp.pitch + x ];
			}
		}

		glyph gl{ };
		gl.advance = static_cast<float>( slot->advance.x ) / 64.0f;
		gl.bearing_x = static_cast<float>( slot->bitmap_left );
		gl.bearing_y = static_cast<float>( slot->bitmap_top );
		gl.width = static_cast<float>( gw );
		gl.height = static_cast<float>( gh );
		gl.atlas_x = static_cast<float>( this->pen_x );
		gl.atlas_y = static_cast<float>( this->pen_y );

		this->glyph_cache[ cp ] = gl;

		this->pen_x += gw + 1;
		this->row_h = std::max( row_h, gh );
		this->atlas_dirty = true;

		return true;
	}

	void draw_list::clear( )
	{
		this->vertices.clear( );
		this->indices.clear( );
		this->commands.clear( );
		this->clip_stack.clear( );
	}

	void draw_list::push_clip( float x, float y, float w, float h )
	{
		clip_rect r{ };
		r.left = static_cast<long>( std::floor( x ) );
		r.top = static_cast<long>( std::floor( y ) );
		r.right = static_cast<long>( std::ceil( x + w ) );
		r.bottom = static_cast<long>( std::ceil( y + h ) );

		if ( !this->clip_stack.empty( ) )
		{
			const auto& p = this->clip_stack.back( );
			r.left = std::max( r.left, p.left );
			r.top = std::max( r.top, p.top );
			r.right = std::min( r.right, p.right );
			r.bottom = std::min( r.bottom, p.bottom );
		}

		this->clip_stack.push_back( r );
	}

	void draw_list::push_clip_absolute( float x, float y, float w, float h )
	{
		clip_rect r{ };
		r.left = static_cast<long>( std::floor( x ) );
		r.top = static_cast<long>( std::floor( y ) );
		r.right = static_cast<long>( std::ceil( x + w ) );
		r.bottom = static_cast<long>( std::ceil( y + h ) );

		this->clip_stack.push_back( r );
	}

	void draw_list::pop_clip( )
	{
		if ( !this->clip_stack.empty( ) )
		{
			this->clip_stack.pop_back( );
		}
	}

	void draw_list::rect_filled( float x, float y, float w, float h, color col )
	{
		if ( w <= 0.0f || h <= 0.0f || col.a == 0 )
		{
			return;
		}

		this->ensure_cmd( nullptr );

		auto a = this->emit_vtx( x, y, 0, 0, col );
		auto b = this->emit_vtx( x + w, y, 1, 0, col );
		auto c = this->emit_vtx( x + w, y + h, 1, 1, col );
		auto d = this->emit_vtx( x, y + h, 0, 1, col );

		this->emit_quad( a, b, c, d );
	}

	void draw_list::rect_filled( float x, float y, float w, float h, color col, corner_radius rounding, bool aa )
	{
		if ( w <= 0.0f || h <= 0.0f || col.a == 0 )
		{
			return;
		}

		if ( rounding.tl <= 0.5f && rounding.tr <= 0.5f && rounding.br <= 0.5f && rounding.bl <= 0.5f )
		{
			this->rect_filled( x, y, w, h, col );
			return;
		}

		std::vector<float> path{ };
		this->build_rounded_rect_path( x, y, w, h, rounding, path );
		this->convex_filled( path, col, aa );
	}

	void draw_list::rect_filled_gradient( float x, float y, float w, float h, color tl, color tr, color br, color bl )
	{
		if ( w <= 0.0f || h <= 0.0f )
		{
			return;
		}

		this->ensure_cmd( nullptr );

		const auto a = this->emit_vtx( x, y, 0, 0, tl );
		const auto b = this->emit_vtx( x + w, y, 1, 0, tr );
		const auto c = this->emit_vtx( x + w, y + h, 1, 1, br );
		const auto d = this->emit_vtx( x, y + h, 0, 1, bl );

		this->emit_quad( a, b, c, d );
	}

	void draw_list::rect_filled_gradient( float x, float y, float w, float h, color tl, color tr, color br, color bl,
										  corner_radius rounding, bool aa )
	{
		if ( w <= 0.0f || h <= 0.0f )
		{
			return;
		}

		if ( rounding.tl <= 0.5f && rounding.tr <= 0.5f && rounding.br <= 0.5f && rounding.bl <= 0.5f )
		{
			this->rect_filled_gradient( x, y, w, h, tl, tr, br, bl );
			return;
		}

		std::vector<float> path{ };
		this->build_rounded_rect_path( x, y, w, h, rounding, path );

		const auto count = static_cast<int>( path.size( ) ) / 2;
		if ( count < 3 )
		{
			return;
		}

		const auto inv_w = 1.0f / w;
		const auto inv_h = 1.0f / h;

		auto lerp_color = [ & ]( float px, float py ) -> color {
			const auto sx = std::clamp( ( px - x ) * inv_w, 0.0f, 1.0f );
			const auto sy = std::clamp( ( py - y ) * inv_h, 0.0f, 1.0f );

			const auto r = static_cast<std::uint8_t>( tl.r * ( 1 - sx ) * ( 1 - sy ) + tr.r * sx * ( 1 - sy ) +
													  bl.r * ( 1 - sx ) * sy + br.r * sx * sy );
			const auto g = static_cast<std::uint8_t>( tl.g * ( 1 - sx ) * ( 1 - sy ) + tr.g * sx * ( 1 - sy ) +
													  bl.g * ( 1 - sx ) * sy + br.g * sx * sy );
			const auto b_ = static_cast<std::uint8_t>( tl.b * ( 1 - sx ) * ( 1 - sy ) + tr.b * sx * ( 1 - sy ) +
													   bl.b * ( 1 - sx ) * sy + br.b * sx * sy );
			const auto a_ = static_cast<std::uint8_t>( tl.a * ( 1 - sx ) * ( 1 - sy ) + tr.a * sx * ( 1 - sy ) +
													   bl.a * ( 1 - sx ) * sy + br.a * sx * sy );

			return color{ r, g, b_, a_ };
		};

		this->ensure_cmd( nullptr );

		if ( !aa )
		{
			std::uint32_t first{ };

			for ( auto i = 0; i < count; ++i )
			{
				const auto px = path[ static_cast<std::size_t>( i ) * 2 ];
				const auto py = path[ static_cast<std::size_t>( i ) * 2 + 1 ];
				const auto v = this->emit_vtx( px, py, 0.5f, 0.5f, lerp_color( px, py ) );

				if ( i == 0 )
				{
					first = v;
				}
			}

			for ( auto i = 0; i < count - 2; ++i )
			{
				this->emit_idx( first, first + static_cast<std::uint32_t>( i + 1 ),
								first + static_cast<std::uint32_t>( i + 2 ) );
			}

			return;
		}

		constexpr auto aa_fringe{ 1.0f };
		constexpr auto aa_half = aa_fringe * 0.5f;

		auto centroid_x{ 0.0f };
		auto centroid_y{ 0.0f };

		for ( auto i = 0; i < count; ++i )
		{
			centroid_x += path[ static_cast<std::size_t>( i ) * 2 ];
			centroid_y += path[ static_cast<std::size_t>( i ) * 2 + 1 ];
		}

		centroid_x /= static_cast<float>( count );
		centroid_y /= static_cast<float>( count );

		std::vector<float> normals( count * 2 );

		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto dx = path[ static_cast<std::size_t>( j ) * 2 ] - path[ static_cast<std::size_t>( i ) * 2 ];
			const auto dy =
				path[ static_cast<std::size_t>( j ) * 2 + 1 ] - path[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto len = std::sqrt( dx * dx + dy * dy );

			if ( len > 0.0001f )
			{
				normals[ static_cast<std::size_t>( i ) * 2 ] = dy / len;
				normals[ static_cast<std::size_t>( i ) * 2 + 1 ] = -dx / len;
			}
		}

		{
			const auto mid_x = ( path[ 0 ] + path[ 2 ] ) * 0.5f;
			const auto mid_y = ( path[ 1 ] + path[ 3 ] ) * 0.5f;
			const auto dot = normals[ 0 ] * ( mid_x - centroid_x ) + normals[ 1 ] * ( mid_y - centroid_y );

			if ( dot < 0.0f )
			{
				for ( auto i = 0; i < count * 2; ++i )
				{
					normals[ i ] = -normals[ i ];
				}
			}
		}

		const auto base = static_cast<std::uint32_t>( this->vertices.size( ) );

		for ( auto i = 0; i < count; ++i )
		{
			const auto prev = ( i + count - 1 ) % count;
			auto nx =
				( normals[ static_cast<std::size_t>( prev ) * 2 ] + normals[ static_cast<std::size_t>( i ) * 2 ] ) *
				0.5f;
			auto ny = ( normals[ static_cast<std::size_t>( prev ) * 2 + 1 ] +
						normals[ static_cast<std::size_t>( i ) * 2 + 1 ] ) *
					  0.5f;
			auto miter{ 1.0f };

			const auto dm = std::sqrt( nx * nx + ny * ny );
			if ( dm > 0.0001f )
			{
				miter = std::min( 1.0f / dm, 4.0f );
				nx /= dm;
				ny /= dm;
			}

			const auto px = path[ static_cast<std::size_t>( i ) * 2 ];
			const auto py = path[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto inset = aa_half * miter;
			const auto outset = aa_half * miter;

			const auto col = lerp_color( px, py );

			this->emit_vtx( px - nx * inset, py - ny * inset, 0.5f, 0.5f, col );
			this->emit_vtx( px + nx * outset, py + ny * outset, 0.5f, 0.5f, col.alpha( 0 ) );
		}

		const auto inner0 = base;

		for ( auto i = 0; i < count - 2; ++i )
		{
			this->emit_idx( inner0, base + static_cast<std::uint32_t>( ( i + 1 ) * 2 ),
							base + static_cast<std::uint32_t>( ( i + 2 ) * 2 ) );
		}

		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto ci = base + static_cast<std::uint32_t>( i * 2 );
			const auto ni = base + static_cast<std::uint32_t>( j * 2 );

			this->emit_quad( ci, ni, ni + 1, ci + 1 );
		}
	}

	bool blur_requested( )
	{
		return detail::g.blur_needed;
	}
	void draw_list::rect_filled_blurred( float x, float y, float w, float h, color tint )
	{
		rect_filled_blurred( x, y, w, h, corner_radius{ }, tint, false );
	}
	void draw_list::rect_filled_blurred( float x, float y, float w, float h, corner_radius r, color tint, bool aa )
	{
		auto* blurred = background_blur_texture( );

		if ( !blurred || detail::g.width <= 0 || detail::g.height <= 0 || w <= 0 || h <= 0 || !tint.a )
		{
			return;
		}
		const auto first = vertices.size( );
		image( x, y, w, h, blurred, r, tint, aa );
		for ( auto i = first; i < vertices.size( ); i++ )
		{
			auto& v = vertices[ i ];
			v.uv[ 0 ] = v.pos[ 0 ] / detail::g.width;
			v.uv[ 1 ] = v.pos[ 1 ] / detail::g.height;
		}
		detail::g.blur_needed = true;
	}

	void draw_list::convex_filled_blurred( std::span<const float> points, color tint, bool aa )
	{
		auto* blurred = background_blur_texture( );
		const auto count = static_cast<int>( points.size( ) ) / 2;

		if ( !blurred || detail::g.width <= 0 || detail::g.height <= 0 || count < 3 || !tint.a )
		{
			return;
		}

		const auto inv_vw = 1.0f / static_cast<float>( detail::g.width );
		const auto inv_vh = 1.0f / static_cast<float>( detail::g.height );

		this->ensure_cmd( blurred );

		if ( !aa )
		{
			std::uint32_t first{ };
			for ( auto i = 0; i < count; ++i )
			{
				const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
				const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];
				const auto vtx = this->emit_vtx( px, py, px * inv_vw, py * inv_vh, tint );
				if ( i == 0 )
				{
					first = vtx;
				}
			}
			for ( auto i = 0; i < count - 2; ++i )
			{
				this->emit_idx( first, first + static_cast<std::uint32_t>( i + 1 ),
								first + static_cast<std::uint32_t>( i + 2 ) );
			}
			detail::g.blur_needed = true;
			return;
		}

		constexpr auto aa_half{ 0.5f };
		const auto transparent = tint.alpha( 0 );

		auto cx{ 0.0f }, cy{ 0.0f };
		for ( auto i = 0; i < count; ++i )
		{
			cx += points[ static_cast<std::size_t>( i ) * 2 ];
			cy += points[ static_cast<std::size_t>( i ) * 2 + 1 ];
		}
		cx /= static_cast<float>( count );
		cy /= static_cast<float>( count );

		std::vector<float> normals( count * 2 );
		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto dx = points[ static_cast<std::size_t>( j ) * 2 ] - points[ static_cast<std::size_t>( i ) * 2 ];
			const auto dy = points[ static_cast<std::size_t>( j ) * 2 + 1 ] - points[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto len = std::sqrt( dx * dx + dy * dy );
			if ( len > 1e-6f )
			{
				auto nx = dy / len;
				auto ny = -dx / len;
				const auto mx = ( points[ static_cast<std::size_t>( i ) * 2 ] + points[ static_cast<std::size_t>( j ) * 2 ] ) * 0.5f;
				const auto my = ( points[ static_cast<std::size_t>( i ) * 2 + 1 ] + points[ static_cast<std::size_t>( j ) * 2 + 1 ] ) * 0.5f;
				if ( nx * ( mx - cx ) + ny * ( my - cy ) < 0.0f )
				{
					nx = -nx;
					ny = -ny;
				}
				normals[ static_cast<std::size_t>( i ) * 2 ] = nx;
				normals[ static_cast<std::size_t>( i ) * 2 + 1 ] = ny;
			}
		}

		std::uint32_t inner_first{ };
		for ( auto i = 0; i < count; ++i )
		{
			const auto prev = ( i + count - 1 ) % count;
			auto nx = normals[ static_cast<std::size_t>( prev ) * 2 ] + normals[ static_cast<std::size_t>( i ) * 2 ];
			auto ny = normals[ static_cast<std::size_t>( prev ) * 2 + 1 ] + normals[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto nlen = std::sqrt( nx * nx + ny * ny );
			if ( nlen > 1e-6f )
			{
				nx /= nlen;
				ny /= nlen;
			}
			const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
			const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto ix = px - nx * aa_half;
			const auto iy = py - ny * aa_half;
			const auto ox = px + nx * aa_half;
			const auto oy = py + ny * aa_half;
			const auto iv = this->emit_vtx( ix, iy, ix * inv_vw, iy * inv_vh, tint );
			( void )this->emit_vtx( ox, oy, ox * inv_vw, oy * inv_vh, transparent );
			if ( i == 0 )
			{
				inner_first = iv;
			}
		}

		for ( auto i = 0; i < count - 2; ++i )
		{
			this->emit_idx( inner_first, inner_first + static_cast<std::uint32_t>( ( i + 1 ) * 2 ),
							inner_first + static_cast<std::uint32_t>( ( i + 2 ) * 2 ) );
		}
		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto i0 = inner_first + static_cast<std::uint32_t>( i * 2 );
			const auto o0 = i0 + 1;
			const auto i1 = inner_first + static_cast<std::uint32_t>( j * 2 );
			const auto o1 = i1 + 1;
			this->emit_quad( i0, o0, o1, i1 );
		}
		detail::g.blur_needed = true;
	}

	void draw_list::circle_filled( float cx, float cy, float radius, color col, int segments, bool aa )
	{
		if ( radius <= 0.0f || col.a == 0 )
		{
			return;
		}

		if ( segments <= 0 )
		{
			segments = this->auto_segments( radius );
		}

		const auto step = 2.0f * std::numbers::pi_v<float> / static_cast<float>( segments );
		std::vector<float> pts( segments * 2 );

		for ( auto i = 0; i < segments; ++i )
		{
			const auto a = step * static_cast<float>( i );
			pts[ static_cast<std::size_t>( i ) * 2 ] = cx + std::cos( a ) * radius;
			pts[ static_cast<std::size_t>( i ) * 2 + 1 ] = cy + std::sin( a ) * radius;
		}

		this->convex_filled( pts, col, aa );
	}

	void draw_list::triangle_filled( float x0, float y0, float x1, float y1, float x2, float y2, color col, bool aa )
	{
		if ( col.a == 0 )
		{
			return;
		}

		if ( aa )
		{
			const float pts[]{ x0, y0, x1, y1, x2, y2 };
			this->convex_filled( std::span<const float>{ pts, 6 }, col, true );
			return;
		}

		this->ensure_cmd( nullptr );

		const auto a = this->emit_vtx( x0, y0, 0, 0, col );
		const auto b = this->emit_vtx( x1, y1, 0, 0, col );
		const auto c = this->emit_vtx( x2, y2, 0, 0, col );

		this->emit_idx( a, b, c );
	}

	void draw_list::quad_filled_gradient( float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
										  color c0, color c1, color c2, color c3 )
	{
		if ( c0.a == 0 && c1.a == 0 && c2.a == 0 && c3.a == 0 )
		{
			return;
		}

		this->ensure_cmd( nullptr );

		const auto v0 = this->emit_vtx( x0, y0, 0, 0, c0 );
		const auto v1 = this->emit_vtx( x1, y1, 0, 0, c1 );
		const auto v2 = this->emit_vtx( x2, y2, 0, 0, c2 );
		const auto v3 = this->emit_vtx( x3, y3, 0, 0, c3 );

		this->emit_quad( v0, v1, v2, v3 );
	}

	void draw_list::convex_filled( std::span<const float> points, color col, bool aa )
	{
		const auto count = static_cast<int>( points.size( ) ) / 2;
		if ( count < 3 || col.a == 0 )
		{
			return;
		}

		this->ensure_cmd( nullptr );

		if ( !aa )
		{
			std::uint32_t first{ };

			for ( auto i = 0; i < count; ++i )
			{
				const auto v = this->emit_vtx( points[ i * 2 ], points[ i * 2 + 1 ], 0.5f, 0.5f, col );

				if ( i == 0 )
				{
					first = v;
				}
			}

			for ( auto i = 0; i < count - 2; ++i )
			{
				this->emit_idx( first, first + static_cast<std::uint32_t>( i + 1 ),
								first + static_cast<std::uint32_t>( i + 2 ) );
			}

			return;
		}

		constexpr auto aa_fringe{ 1.0f };
		constexpr auto aa_half = aa_fringe * 0.5f;

		const auto transparent = col.alpha( 0 );

		auto centroid_x{ 0.0f };
		auto centroid_y{ 0.0f };

		for ( auto i = 0; i < count; ++i )
		{
			centroid_x += points[ static_cast<std::size_t>( i ) * 2 ];
			centroid_y += points[ static_cast<std::size_t>( i ) * 2 + 1 ];
		}

		centroid_x /= static_cast<float>( count );
		centroid_y /= static_cast<float>( count );

		std::vector<float> normals( count * 2 );

		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto dx = points[ static_cast<std::size_t>( j ) * 2 ] - points[ static_cast<std::size_t>( i ) * 2 ];
			const auto dy =
				points[ static_cast<std::size_t>( j ) * 2 + 1 ] - points[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto len = std::sqrt( dx * dx + dy * dy );

			if ( len > 0.0001f )
			{
				normals[ static_cast<std::size_t>( i ) * 2 ] = dy / len;
				normals[ static_cast<std::size_t>( i ) * 2 + 1 ] = -dx / len;
			}
		}

		{
			const auto mid_x = ( points[ 0 ] + points[ 2 ] ) * 0.5f;
			const auto mid_y = ( points[ 1 ] + points[ 3 ] ) * 0.5f;
			const auto to_mid_x = mid_x - centroid_x;
			const auto to_mid_y = mid_y - centroid_y;
			const auto dot = normals[ 0 ] * to_mid_x + normals[ 1 ] * to_mid_y;

			if ( dot < 0.0f )
			{
				for ( auto i = 0; i < count * 2; ++i )
				{
					normals[ i ] = -normals[ i ];
				}
			}
		}

		const auto base = static_cast<std::uint32_t>( this->vertices.size( ) );

		for ( auto i = 0; i < count; ++i )
		{
			const auto prev = ( i + count - 1 ) % count;

			auto nx =
				( normals[ static_cast<std::size_t>( prev ) * 2 ] + normals[ static_cast<std::size_t>( i ) * 2 ] ) *
				0.5f;
			auto ny = ( normals[ static_cast<std::size_t>( prev ) * 2 + 1 ] +
						normals[ static_cast<std::size_t>( i ) * 2 + 1 ] ) *
					  0.5f;
			auto miter{ 1.0f };

			const auto dm = std::sqrt( nx * nx + ny * ny );
			if ( dm > 0.0001f )
			{
				miter = 1.0f / dm;
				nx /= dm;
				ny /= dm;
			}

			miter = std::min( miter, 4.0f );

			const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
			const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];

			const auto inset = aa_half * miter;
			const auto outset = aa_half * miter;

			this->emit_vtx( px - nx * inset, py - ny * inset, 0.5f, 0.5f, col );
			this->emit_vtx( px + nx * outset, py + ny * outset, 0.5f, 0.5f, transparent );
		}

		const auto inner0 = base;
		for ( auto i = 0; i < count - 2; ++i )
		{
			this->emit_idx( inner0, base + static_cast<std::uint32_t>( ( i + 1 ) * 2 ),
							base + static_cast<std::uint32_t>( ( i + 2 ) * 2 ) );
		}

		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto ci = base + static_cast<std::uint32_t>( i * 2 );
			const auto co = ci + 1;
			const auto ni = base + static_cast<std::uint32_t>( j * 2 );
			const auto no_ = ni + 1;

			this->emit_quad( ci, ni, no_, co );
		}
	}

	void draw_list::rect( float x, float y, float w, float h, color col, float thickness, bool aa )
	{
		if ( w <= 0.0f || h <= 0.0f || col.a == 0 || thickness <= 0.0f )
		{
			return;
		}

		const float pts[]{ x, y, x + w, y, x + w, y + h, x, y + h };
		this->polyline( std::span<const float>{ pts, 8 }, col, true, thickness, aa );
	}

	void draw_list::rect( float x, float y, float w, float h, color col, corner_radius rounding, float thickness,
						  bool aa )
	{
		if ( w <= 0.0f || h <= 0.0f || col.a == 0 || thickness <= 0.0f )
		{
			return;
		}

		if ( rounding.tl <= 0.5f && rounding.tr <= 0.5f && rounding.br <= 0.5f && rounding.bl <= 0.5f )
		{
			this->rect( x, y, w, h, col, thickness, aa );
			return;
		}

		std::vector<float> path{ };
		this->build_rounded_rect_path( x, y, w, h, rounding, path );
		this->polyline( path, col, true, thickness, aa );
	}

	void draw_list::circle( float cx, float cy, float radius, color col, float thickness, int segments, bool aa )
	{
		if ( radius <= 0.0f || col.a == 0 || thickness <= 0.0f )
		{
			return;
		}

		if ( segments <= 0 )
		{
			segments = this->auto_segments( radius );
		}

		const auto step = 2.0f * std::numbers::pi_v<float> / static_cast<float>( segments );
		std::vector<float> pts( segments * 2 );

		for ( auto i = 0; i < segments; ++i )
		{
			const auto a = step * static_cast<float>( i );
			pts[ static_cast<std::size_t>( i ) * 2 ] = cx + std::cos( a ) * radius;
			pts[ static_cast<std::size_t>( i ) * 2 + 1 ] = cy + std::sin( a ) * radius;
		}

		this->polyline( pts, col, true, thickness, aa );
	}

	void draw_list::line( float x0, float y0, float x1, float y1, color col, float thickness, bool aa )
	{
		if ( col.a == 0 || thickness <= 0.0f )
		{
			return;
		}

		const auto dx = x1 - x0;
		const auto dy = y1 - y0;
		const auto len = std::sqrt( dx * dx + dy * dy );

		if ( len < 0.0001f )
		{
			return;
		}

		if ( aa )
		{
			const float pts[]{ x0, y0, x1, y1 };
			this->polyline( std::span<const float>{ pts, 4 }, col, false, thickness, true );
			return;
		}

		const auto nx = -dy / len;
		const auto ny = dx / len;
		const auto half = thickness * 0.5f;

		this->ensure_cmd( nullptr );

		const auto a = this->emit_vtx( x0 + nx * half, y0 + ny * half, 0, 0, col );
		const auto b = this->emit_vtx( x1 + nx * half, y1 + ny * half, 1, 0, col );
		const auto c = this->emit_vtx( x1 - nx * half, y1 - ny * half, 1, 1, col );
		const auto d = this->emit_vtx( x0 - nx * half, y0 - ny * half, 0, 1, col );

		this->emit_quad( a, b, c, d );
	}

	void draw_list::polyline( std::span<const float> points, color col, bool closed, float thickness, bool aa )
	{
		const auto count = static_cast<int>( points.size( ) ) / 2;
		if ( count < 2 || col.a == 0 || thickness <= 0.0f )
		{
			return;
		}

		const auto seg_count = closed ? count : ( count - 1 );

		this->ensure_cmd( nullptr );

		std::vector<float> normals( seg_count * 2 );

		for ( auto i = 0; i < seg_count; ++i )
		{
			const auto j = closed ? ( ( i + 1 ) % count ) : ( i + 1 );
			const auto dx = points[ static_cast<std::size_t>( j ) * 2 ] - points[ static_cast<std::size_t>( i ) * 2 ];
			const auto dy =
				points[ static_cast<std::size_t>( j ) * 2 + 1 ] - points[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto len = std::sqrt( dx * dx + dy * dy );

			if ( len > 0.0001f )
			{
				normals[ static_cast<std::size_t>( i ) * 2 ] = -dy / len;
				normals[ static_cast<std::size_t>( i ) * 2 + 1 ] = dx / len;
			}
		}

		auto get_normal = [ & ]( int i, float& out_nx, float& out_ny, float& out_miter ) {
			if ( closed )
			{
				const auto prev = ( ( i - 1 ) + seg_count ) % seg_count;
				out_nx = ( normals[ static_cast<std::size_t>( prev ) * 2 ] +
						   normals[ ( static_cast<std::size_t>( i ) % seg_count ) * 2 ] ) *
						 0.5f;
				out_ny = ( normals[ static_cast<std::size_t>( prev ) * 2 + 1 ] +
						   normals[ ( static_cast<std::size_t>( i ) % seg_count ) * 2 + 1 ] ) *
						 0.5f;
			}
			else if ( i == 0 )
			{
				out_nx = normals[ 0 ];
				out_ny = normals[ 1 ];
			}
			else if ( i == count - 1 )
			{
				out_nx = normals[ ( static_cast<std::size_t>( seg_count ) - 1 ) * 2 ];
				out_ny = normals[ ( static_cast<std::size_t>( seg_count ) - 1 ) * 2 + 1 ];
			}
			else
			{
				out_nx = ( normals[ ( static_cast<std::size_t>( i ) - 1 ) * 2 ] +
						   normals[ static_cast<std::size_t>( i ) * 2 ] ) *
						 0.5f;
				out_ny = ( normals[ ( static_cast<std::size_t>( i ) - 1 ) * 2 + 1 ] +
						   normals[ static_cast<std::size_t>( i ) * 2 + 1 ] ) *
						 0.5f;
			}

			const auto dm = std::sqrt( out_nx * out_nx + out_ny * out_ny );
			if ( dm > 0.0001f )
			{
				out_nx /= dm;
				out_ny /= dm;
				out_miter = std::min( 1.0f / dm, 4.0f );
			}
			else
			{
				out_miter = 1.0f;
			}
		};

		if ( !aa )
		{
			const auto half = thickness * 0.5f;
			std::uint32_t first_top{ };

			for ( auto i = 0; i < count; ++i )
			{
				const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
				const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];

				float nx, ny, miter;
				get_normal( i, nx, ny, miter );

				const auto ext = half * miter;

				auto top = this->emit_vtx( px + nx * ext, py + ny * ext, 0, 0, col );
				this->emit_vtx( px - nx * ext, py - ny * ext, 1, 1, col );

				if ( i == 0 )
				{
					first_top = top;
				}
			}

			for ( auto i = 0; i < seg_count; ++i )
			{
				const auto j = closed ? ( ( i + 1 ) % count ) : ( i + 1 );
				const auto ct = first_top + static_cast<std::uint32_t>( i * 2 );
				const auto cb = ct + 1;
				const auto nt = first_top + static_cast<std::uint32_t>( j * 2 );
				const auto nb = nt + 1;

				this->emit_quad( ct, nt, nb, cb );
			}

			return;
		}

		constexpr auto fringe{ 1.0f };
		const auto half = ( thickness - fringe ) * 0.5f;
		const auto half_stroke = std::max( half, 0.0f );
		const auto half_outer = half_stroke + fringe;
		const auto transparent = col.alpha( 0 );

		const auto base = static_cast<std::uint32_t>( this->vertices.size( ) );

		for ( auto i = 0; i < count; ++i )
		{
			const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
			const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];

			float nx, ny, miter;
			get_normal( i, nx, ny, miter );

			const auto stroke_ext = half_stroke * miter;
			const auto outer_ext = half_outer * miter;

			this->emit_vtx( px + nx * outer_ext, py + ny * outer_ext, 0, 0, transparent );
			this->emit_vtx( px + nx * stroke_ext, py + ny * stroke_ext, 0, 0, col );
			this->emit_vtx( px - nx * stroke_ext, py - ny * stroke_ext, 1, 1, col );
			this->emit_vtx( px - nx * outer_ext, py - ny * outer_ext, 1, 1, transparent );
		}

		for ( auto i = 0; i < seg_count; ++i )
		{
			const auto j = closed ? ( ( i + 1 ) % count ) : ( i + 1 );
			const auto ci = base + static_cast<std::uint32_t>( i * 4 );
			const auto ni = base + static_cast<std::uint32_t>( j * 4 );

			this->emit_quad( ci + 0, ci + 1, ni + 1, ni + 0 );
			this->emit_quad( ci + 1, ci + 2, ni + 2, ni + 1 );
			this->emit_quad( ci + 2, ci + 3, ni + 3, ni + 2 );
		}
	}

	void draw_list::polyline_gradient( std::span<const float> points, std::span<const color> colors, bool closed,
									   float thickness, bool aa )
	{
		const auto count = static_cast<int>( points.size( ) ) / 2;
		if ( count < 2 || thickness <= 0.0f || colors.empty( ) )
		{
			return;
		}

		const auto seg_count = closed ? count : ( count - 1 );

		this->ensure_cmd( nullptr );

		std::vector<float> normals( seg_count * 2 );

		for ( auto i = 0; i < seg_count; ++i )
		{
			const auto j = closed ? ( ( i + 1 ) % count ) : ( i + 1 );
			const auto dx = points[ static_cast<std::size_t>( j ) * 2 ] - points[ static_cast<std::size_t>( i ) * 2 ];
			const auto dy =
				points[ static_cast<std::size_t>( j ) * 2 + 1 ] - points[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto len = std::sqrt( dx * dx + dy * dy );

			if ( len > 0.0001f )
			{
				normals[ static_cast<std::size_t>( i ) * 2 ] = -dy / len;
				normals[ static_cast<std::size_t>( i ) * 2 + 1 ] = dx / len;
			}
		}

		auto get_normal = [ & ]( int i, float& out_nx, float& out_ny, float& out_miter ) {
			if ( closed )
			{
				const auto prev = ( ( i - 1 ) + seg_count ) % seg_count;
				out_nx = ( normals[ static_cast<std::size_t>( prev ) * 2 ] +
						   normals[ ( static_cast<std::size_t>( i ) % seg_count ) * 2 ] ) *
						 0.5f;
				out_ny = ( normals[ static_cast<std::size_t>( prev ) * 2 + 1 ] +
						   normals[ ( static_cast<std::size_t>( i ) % seg_count ) * 2 + 1 ] ) *
						 0.5f;
			}
			else if ( i == 0 )
			{
				out_nx = normals[ 0 ];
				out_ny = normals[ 1 ];
			}
			else if ( i == count - 1 )
			{
				out_nx = normals[ ( static_cast<std::size_t>( seg_count ) - 1 ) * 2 ];
				out_ny = normals[ ( static_cast<std::size_t>( seg_count ) - 1 ) * 2 + 1 ];
			}
			else
			{
				out_nx = ( normals[ ( static_cast<std::size_t>( i ) - 1 ) * 2 ] +
						   normals[ static_cast<std::size_t>( i ) * 2 ] ) *
						 0.5f;
				out_ny = ( normals[ ( static_cast<std::size_t>( i ) - 1 ) * 2 + 1 ] +
						   normals[ static_cast<std::size_t>( i ) * 2 + 1 ] ) *
						 0.5f;
			}

			const auto dm = std::sqrt( out_nx * out_nx + out_ny * out_ny );
			if ( dm > 0.0001f )
			{
				out_nx /= dm;
				out_ny /= dm;
				out_miter = std::min( 1.0f / dm, 4.0f );
			}
			else
			{
				out_miter = 1.0f;
			}
		};

		auto get_color = [ & ]( int i ) -> color {
			return colors[ std::min( static_cast<std::size_t>( i ), colors.size( ) - 1 ) ];
		};

		if ( !aa )
		{
			const auto half = thickness * 0.5f;
			std::uint32_t first_top{ };

			for ( auto i = 0; i < count; ++i )
			{
				const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
				const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];
				const auto c = get_color( i );

				float nx, ny, miter;
				get_normal( i, nx, ny, miter );

				const auto ext = half * miter;

				auto top = this->emit_vtx( px + nx * ext, py + ny * ext, 0, 0, c );
				this->emit_vtx( px - nx * ext, py - ny * ext, 1, 1, c );

				if ( i == 0 )
				{
					first_top = top;
				}
			}

			for ( auto i = 0; i < seg_count; ++i )
			{
				const auto j = closed ? ( ( i + 1 ) % count ) : ( i + 1 );
				const auto ct = first_top + static_cast<std::uint32_t>( i * 2 );
				const auto cb = ct + 1;
				const auto nt = first_top + static_cast<std::uint32_t>( j * 2 );
				const auto nb = nt + 1;

				this->emit_quad( ct, nt, nb, cb );
			}

			return;
		}

		constexpr auto fringe{ 1.0f };
		const auto half = ( thickness - fringe ) * 0.5f;
		const auto half_stroke = std::max( half, 0.0f );
		const auto half_outer = half_stroke + fringe;

		const auto base = static_cast<std::uint32_t>( this->vertices.size( ) );

		for ( auto i = 0; i < count; ++i )
		{
			const auto px = points[ static_cast<std::size_t>( i ) * 2 ];
			const auto py = points[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto c = get_color( i );
			const auto transparent = c.alpha( 0 );

			float nx, ny, miter;
			get_normal( i, nx, ny, miter );

			const auto stroke_ext = half_stroke * miter;
			const auto outer_ext = half_outer * miter;

			this->emit_vtx( px + nx * outer_ext, py + ny * outer_ext, 0, 0, transparent );
			this->emit_vtx( px + nx * stroke_ext, py + ny * stroke_ext, 0, 0, c );
			this->emit_vtx( px - nx * stroke_ext, py - ny * stroke_ext, 1, 1, c );
			this->emit_vtx( px - nx * outer_ext, py - ny * outer_ext, 1, 1, transparent );
		}

		for ( auto i = 0; i < seg_count; ++i )
		{
			const auto j = closed ? ( ( i + 1 ) % count ) : ( i + 1 );
			const auto ci = base + static_cast<std::uint32_t>( i * 4 );
			const auto ni = base + static_cast<std::uint32_t>( j * 4 );

			this->emit_quad( ci + 0, ci + 1, ni + 1, ni + 0 );
			this->emit_quad( ci + 1, ci + 2, ni + 2, ni + 1 );
			this->emit_quad( ci + 2, ci + 3, ni + 3, ni + 2 );
		}
	}

	void draw_list::text( float x, float y, std::string_view str, color col, font* f )
	{
		if ( str.empty( ) || col.a == 0 )
		{
			return;
		}

		if ( !f )
		{
			f = current_font( );
		}

		if ( !f || !f->atlas_srv )
		{
			return;
		}

		auto cx = std::floor( x );
		auto cy = std::floor( y + f->ascent ) + f->baseline_offset;

		auto p = str.data( );
		auto end = p + str.size( );

		while ( p < end )
		{
			const auto cp = detail::decode_utf8( p, end );
			if ( cp == U'\n' )
			{
				cx = std::floor( x );
				cy += f->line_height;
				continue;
			}

			if ( cp < 32 )
			{
				continue;
			}

			auto [ owner, gl ] = f->resolve( cp );

			if ( gl->width > 0.0f && gl->height > 0.0f )
			{
				owner->flush_atlas( );

				const auto inv_w = 1.0f / static_cast<float>( owner->atlas_w );
				const auto inv_h = 1.0f / static_cast<float>( owner->atlas_h );

				this->ensure_cmd( owner->atlas_srv.get( ) );

				const auto gx = cx + gl->bearing_x;
				const auto gy = cy - gl->bearing_y;
				const auto gw = gl->width;
				const auto gh = gl->height;

				const auto u0 = gl->atlas_x * inv_w;
				const auto v0 = gl->atlas_y * inv_h;
				const auto u1 = ( gl->atlas_x + gl->width ) * inv_w;
				const auto v1 = ( gl->atlas_y + gl->height ) * inv_h;

				auto a = this->emit_vtx( gx, gy, u0, v0, col );
				auto b = this->emit_vtx( gx + gw, gy, u1, v0, col );
				auto c2 = this->emit_vtx( gx + gw, gy + gh, u1, v1, col );
				auto d = this->emit_vtx( gx, gy + gh, u0, v1, col );
				this->emit_quad( a, b, c2, d );
			}

			cx += gl->advance;
		}
	}

	void draw_list::text( float x, float y, std::string_view str, color col, text_style style, font* f )
	{
		this->text( x, y, str, col, style, color{ }, f );
	}

	void draw_list::text( float x, float y, std::string_view str, color col, text_style style, color shadow_col,
						  font* f )
	{
		if ( str.empty( ) || col.a == 0 )
		{
			return;
		}

		const auto default_shadow = color{ 0, 0, 0, static_cast<std::uint8_t>( static_cast<float>( col.a ) * 0.64f ) };
		const auto& effect_col = shadow_col.a > 0 ? shadow_col : default_shadow;

		switch ( style )
		{
		case text_style::shadowed:
			this->text( x + 1.0f, y + 1.0f, str, effect_col, f );
			break;

		case text_style::outlined: {
			constexpr float offsets[][ 2 ]{ { -1.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, -1.0f }, { 0.0f, 1.0f } };

			for ( const auto& [ ox, oy ] : offsets )
			{
				this->text( x + ox, y + oy, str, effect_col, f );
			}

			break;
		}

		default:
			break;
		}

		this->text( x, y, str, col, f );
	}

	void draw_list::image( float x, float y, float w, float h, texture* tex, color tint )
	{
		this->image_uv( x, y, w, h, tex, 0, 0, 1, 1, tint );
	}

	void draw_list::image( float x, float y, float w, float h, texture* tex, corner_radius rounding, color tint,
						   bool aa )
	{
		if ( !tex || w <= 0.0f || h <= 0.0f || tint.a == 0 )
		{
			return;
		}

		if ( rounding.tl <= 0.5f && rounding.tr <= 0.5f && rounding.br <= 0.5f && rounding.bl <= 0.5f )
		{
			this->image( x, y, w, h, tex, tint );
			return;
		}

		std::vector<float> path{ };
		this->build_rounded_rect_path( x, y, w, h, rounding, path );

		const auto count = static_cast<int>( path.size( ) ) / 2;
		if ( count < 3 )
		{
			return;
		}

		const auto inv_w = 1.0f / w;
		const auto inv_h = 1.0f / h;

		this->ensure_cmd( tex );

		if ( !aa )
		{
			std::uint32_t first{ };

			for ( auto i = 0; i < count; ++i )
			{
				const auto px = path[ static_cast<std::size_t>( i ) * 2 ];
				const auto py = path[ static_cast<std::size_t>( i ) * 2 + 1 ];
				const auto u = std::clamp( ( px - x ) * inv_w, 0.0f, 1.0f );
				const auto v = std::clamp( ( py - y ) * inv_h, 0.0f, 1.0f );
				const auto vtx = this->emit_vtx( px, py, u, v, tint );

				if ( i == 0 )
				{
					first = vtx;
				}
			}

			for ( auto i = 0; i < count - 2; ++i )
			{
				this->emit_idx( first, first + static_cast<std::uint32_t>( i + 1 ),
								first + static_cast<std::uint32_t>( i + 2 ) );
			}

			return;
		}

		constexpr auto aa_fringe{ 1.0f };
		constexpr auto aa_half = aa_fringe * 0.5f;

		const auto transparent = tint.alpha( 0 );

		auto centroid_x{ 0.0f };
		auto centroid_y{ 0.0f };

		for ( auto i = 0; i < count; ++i )
		{
			centroid_x += path[ static_cast<std::size_t>( i ) * 2 ];
			centroid_y += path[ static_cast<std::size_t>( i ) * 2 + 1 ];
		}

		centroid_x /= static_cast<float>( count );
		centroid_y /= static_cast<float>( count );

		std::vector<float> normals( count * 2 );

		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto dx = path[ static_cast<std::size_t>( j ) * 2 ] - path[ static_cast<std::size_t>( i ) * 2 ];
			const auto dy =
				path[ static_cast<std::size_t>( j ) * 2 + 1 ] - path[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto len = std::sqrt( dx * dx + dy * dy );

			if ( len > 0.0001f )
			{
				normals[ static_cast<std::size_t>( i ) * 2 ] = dy / len;
				normals[ static_cast<std::size_t>( i ) * 2 + 1 ] = -dx / len;
			}
		}

		{
			const auto mid_x = ( path[ 0 ] + path[ 2 ] ) * 0.5f;
			const auto mid_y = ( path[ 1 ] + path[ 3 ] ) * 0.5f;
			const auto dot = normals[ 0 ] * ( mid_x - centroid_x ) + normals[ 1 ] * ( mid_y - centroid_y );

			if ( dot < 0.0f )
			{
				for ( auto i = 0; i < count * 2; ++i )
				{
					normals[ i ] = -normals[ i ];
				}
			}
		}

		const auto base = static_cast<std::uint32_t>( this->vertices.size( ) );

		for ( auto i = 0; i < count; ++i )
		{
			const auto prev = ( i + count - 1 ) % count;
			auto nx =
				( normals[ static_cast<std::size_t>( prev ) * 2 ] + normals[ static_cast<std::size_t>( i ) * 2 ] ) *
				0.5f;
			auto ny = ( normals[ static_cast<std::size_t>( prev ) * 2 + 1 ] +
						normals[ static_cast<std::size_t>( i ) * 2 + 1 ] ) *
					  0.5f;

			const auto dm = std::sqrt( nx * nx + ny * ny );
			auto miter{ 1.0f };

			if ( dm > 0.0001f )
			{
				miter = std::min( 1.0f / dm, 4.0f );
				nx /= dm;
				ny /= dm;
			}

			const auto px = path[ static_cast<std::size_t>( i ) * 2 ];
			const auto py = path[ static_cast<std::size_t>( i ) * 2 + 1 ];
			const auto inset = aa_half * miter;
			const auto outset = aa_half * miter;

			const auto u = std::clamp( ( px - x ) * inv_w, 0.0f, 1.0f );
			const auto v = std::clamp( ( py - y ) * inv_h, 0.0f, 1.0f );

			this->emit_vtx( px - nx * inset, py - ny * inset, u, v, tint );
			this->emit_vtx( px + nx * outset, py + ny * outset, u, v, transparent );
		}

		const auto inner0 = base;
		for ( auto i = 0; i < count - 2; ++i )
		{
			this->emit_idx( inner0, base + static_cast<std::uint32_t>( ( i + 1 ) * 2 ),
							base + static_cast<std::uint32_t>( ( i + 2 ) * 2 ) );
		}

		for ( auto i = 0; i < count; ++i )
		{
			const auto j = ( i + 1 ) % count;
			const auto ci = base + static_cast<std::uint32_t>( i * 2 );
			const auto ni = base + static_cast<std::uint32_t>( j * 2 );

			this->emit_quad( ci, ni, ni + 1, ci + 1 );
		}
	}

	void draw_list::image_uv( float x, float y, float w, float h, texture* tex, float u0, float v0, float u1, float v1,
							  color tint )
	{
		if ( !tex || w <= 0.0f || h <= 0.0f || tint.a == 0 )
		{
			return;
		}

		this->ensure_cmd( tex );

		const auto a = this->emit_vtx( x, y, u0, v0, tint );
		const auto b = this->emit_vtx( x + w, y, u1, v0, tint );
		const auto c = this->emit_vtx( x + w, y + h, u1, v1, tint );
		const auto d = this->emit_vtx( x, y + h, u0, v1, tint );

		this->emit_quad( a, b, c, d );
	}

	void draw_list::ensure_cmd( texture* texture )
	{
		auto tex = texture ? texture : detail::g.white_srv.get( );
		const auto has_clip = !this->clip_stack.empty( );
		clip_rect clip{ };

		if ( has_clip )
		{
			clip = this->clip_stack.back( );
		}

		if ( !this->commands.empty( ) )
		{
			auto& last = this->commands.back( );
			if ( last.texture == tex && last.has_scissor == has_clip )
			{
				if ( !has_clip )
				{
					return;
				}

				if ( last.scissor.left == clip.left && last.scissor.top == clip.top &&
					 last.scissor.right == clip.right && last.scissor.bottom == clip.bottom )
				{
					return;
				}
			}
		}

		draw_cmd cmd{ };
		cmd.idx_offset = static_cast<std::uint32_t>( this->indices.size( ) );
		cmd.texture = tex;
		cmd.has_scissor = has_clip;
		cmd.scissor = clip;
		this->commands.push_back( cmd );
	}

	std::uint32_t draw_list::emit_vtx( float x, float y, float u, float v, color c )
	{
		auto idx = static_cast<std::uint32_t>( this->vertices.size( ) );
		this->vertices.push_back( { { x, y }, { u, v }, c } );
		return idx;
	}

	void draw_list::emit_idx( std::uint32_t a, std::uint32_t b, std::uint32_t c )
	{
		this->indices.push_back( a );
		this->indices.push_back( b );
		this->indices.push_back( c );
		this->commands.back( ).idx_count += 3;
	}

	void draw_list::emit_quad( std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d )
	{
		this->emit_idx( a, b, c );
		this->emit_idx( a, c, d );
	}

	int draw_list::auto_segments( float radius ) const
	{
		if ( radius <= 0.0f )
		{
			return 4;
		}

		const auto segs = static_cast<int>( std::ceil( std::numbers::pi_v<float> * 2.0f * radius / 1.5f ) );
		return std::clamp( segs, 24, 128 );
	}

	void draw_list::build_rounded_rect_path( float x, float y, float w, float h, corner_radius r,
											 std::vector<float>& path ) const
	{
		path.clear( );

		const auto max_r = std::min( w, h ) * 0.5f;
		r.tl = std::clamp( r.tl, 0.0f, max_r );
		r.tr = std::clamp( r.tr, 0.0f, max_r );
		r.br = std::clamp( r.br, 0.0f, max_r );
		r.bl = std::clamp( r.bl, 0.0f, max_r );

		constexpr auto half_pi = std::numbers::pi_v<float> * 0.5f;

		auto arc = [ & ]( float cx, float cy, float radius, float start_angle, int segments ) {
			if ( radius <= 0.5f )
			{
				if ( path.empty( ) || path[ path.size( ) - 2 ] != cx || path[ path.size( ) - 1 ] != cy )
				{
					path.push_back( cx );
					path.push_back( cy );
				}

				return;
			}

			const auto step = half_pi / static_cast<float>( segments );

			for ( auto i = 0; i < segments; ++i )
			{
				const auto a = start_angle + step * static_cast<float>( i );
				path.push_back( cx + std::cos( a ) * radius );
				path.push_back( cy + std::sin( a ) * radius );
			}
		};

		const auto segs_tl = std::max( 1, this->auto_segments( r.tl ) / 4 );
		arc( x + r.tl, y + r.tl, r.tl, std::numbers::pi_v<float>, segs_tl );

		const auto segs_tr = std::max( 1, this->auto_segments( r.tr ) / 4 );
		arc( x + w - r.tr, y + r.tr, r.tr, std::numbers::pi_v<float> + half_pi, segs_tr );

		const auto segs_br = std::max( 1, this->auto_segments( r.br ) / 4 );
		arc( x + w - r.br, y + h - r.br, r.br, 0.0f, segs_br );

		const auto segs_bl = std::max( 1, this->auto_segments( r.bl ) / 4 );
		arc( x + r.bl, y + h - r.bl, r.bl, half_pi, segs_bl );
	}

	void gif_image::update( float dt )
	{
		if ( this->frames.size( ) <= 1 )
		{
			return;
		}

		this->elapsed += dt;

		while ( this->elapsed >= this->frames[ this->current_idx ].delay )
		{
			this->elapsed -= this->frames[ this->current_idx ].delay;
			this->current_idx = ( this->current_idx + 1 ) % static_cast<int>( this->frames.size( ) );
		}
	}

	void gif_image::reset( )
	{
		this->current_idx = 0;
		this->elapsed = 0.0f;
	}

	texture* gif_image::current_srv( ) const
	{
		if ( this->composited.empty( ) )
		{
			return nullptr;
		}

		return this->composited[ this->current_idx ].get( );
	}

	bool initialize( )
	{
		const std::uint8_t white[ 4 ] = { 255, 255, 255, 255 };
		detail::g.white_srv = create_srv_from_rgba( white, 1, 1 );
		auto data = std::as_bytes( std::span( resources::fonts::inter::bold ) );
		auto* inter = load_font( data, 15.f );
		if ( !detail::g.white_srv || !inter )
		{
			return false;
		}
		inter->fallback = load_font( std::as_bytes( std::span( ::fonts::noto_math ) ), 15.f );
		return true;
	}
	void shutdown( )
	{
		shutdown_glow( );
		detail::g.font_stack.clear( );
		detail::g.fonts.clear( );
		detail::g.white_srv.reset( );
		detail::g.primary_font = nullptr;
	}
	void set_viewport( int w, int h )
	{
		detail::g.width = w;
		detail::g.height = h;
	}
	void begin_frame( bool timing )
	{
		detail::g.blur_needed = false;
		for ( auto& list : detail::g.lists )
		{
			list.clear( );
		}
		for ( auto& list : detail::g.glow_lists )
		{
			list.clear( );
		}
		if ( timing )
		{
			auto now = std::chrono::steady_clock::now( );
			detail::g.dt =
				std::clamp( std::chrono::duration<float>( now - detail::g.last_time ).count( ), .0001f, .1f );
			detail::g.last_time = now;
			detail::g.fps = .9f * detail::g.fps + .1f / detail::g.dt;
		}
	}
	void end_frame( )
	{
		for ( auto& f : detail::g.fonts )
		{
			f->flush_atlas( );
		}
	}
	draw_list& get( layer l )
	{
		return detail::g.lists[ static_cast<int>( l ) ];
	}
	draw_list& get_glow( layer l )
	{
		return detail::g.glow_lists[ static_cast<int>( l ) ];
	}
	font* load_font( std::span<const std::byte> data, float size, int aw, int ah )
	{
		if ( data.empty( ) || size <= 0 || aw <= 0 || ah <= 0 || aw > 4096 || ah > 4096 )
		{
			return nullptr;
		}
		auto f = std::make_unique<font>( );
		f->font_data.assign( data.begin( ), data.end( ) );
		FT_Library library{ };
		if ( FT_Init_FreeType( &library ) )
		{
			return nullptr;
		}
		f->ft_library = library;
		FT_Face face{ };
		if ( FT_New_Memory_Face( library, reinterpret_cast<const FT_Byte*>( f->font_data.data( ) ),
								 f->font_data.size( ), 0, &face ) )
		{
			return nullptr;
		}
		f->ft_face = face;
		FT_Size_RequestRec req{ };
		req.type = FT_SIZE_REQUEST_TYPE_REAL_DIM;
		req.height = static_cast<FT_Long>( size * 64 );
		if ( FT_Request_Size( face, &req ) )
		{
			return nullptr;
		}
		f->size = size;
		f->atlas_w = aw;
		f->atlas_h = ah;
		f->ascent = FT_MulFix( face->ascender, face->size->metrics.y_scale ) / 64.f;
		f->descent = FT_MulFix( face->descender, face->size->metrics.y_scale ) / 64.f;

		f->line_height = std::round( size );
		f->atlas_bitmap.resize( size_t( aw ) * ah * 4 );
		for ( char32_t c = 32; c < 128; c++ )
		{
			f->rasterize( c );
		}
		for ( char32_t c = 0x400; c < 0x500; c++ )
		{
			if ( f->has_glyph( c ) )
			{
				f->rasterize( c );
			}
		}
		f->rasterize( U'\ufffd' );
		if ( auto it = f->glyph_cache.find( U'\ufffd' ); it != f->glyph_cache.end( ) )
		{
			f->missing_glyph = it->second;
		}
		f->atlas_srv = create_srv_from_rgba( f->atlas_bitmap.data( ), aw, ah, false );
		if ( !f->atlas_srv )
		{
			return nullptr;
		}
		f->atlas_dirty = false;
		auto* result = f.get( );
		detail::g.fonts.push_back( std::move( f ) );
		if ( !detail::g.primary_font )
		{
			detail::g.primary_font = result;
			detail::g.font_stack.push_back( result );
		}
		return result;
	}
	void push_font( font* f )
	{
		detail::g.font_stack.push_back( f ? f : detail::g.primary_font );
	}
	void pop_font( )
	{
		if ( detail::g.font_stack.size( ) > 1 )
		{
			detail::g.font_stack.pop_back( );
		}
	}
	font* current_font( )
	{
		return detail::g.font_stack.empty( ) ? detail::g.primary_font : detail::g.font_stack.back( );
	}
	font* primary_font( )
	{
		return detail::g.primary_font;
	}
	std::pair<int, int> viewport_size( )
	{
		return { detail::g.width, detail::g.height };
	}
	std::pair<float, float> measure_text( std::string_view text, font* f )
	{
		if ( !f )
		{
			f = current_font( );
		}
		return f ? f->measure( text ) : std::pair<float, float>{ 0, 0 };
	}
	float delta_time( )
	{
		return detail::g.dt;
	}
	float framerate( )
	{
		return detail::g.fps;
	}
	std::shared_ptr<texture> load_texture( std::span<const std::byte> data, int* ow, int* oh )
	{
		int w, h, n;
		auto* pixels = stbi_load_from_memory( reinterpret_cast<const unsigned char*>( data.data( ) ), data.size( ), &w,
											  &h, &n, 4 );
		if ( !pixels )
		{
			return { };
		}
		std::unique_ptr<unsigned char, decltype( &stbi_image_free )> holder( pixels, stbi_image_free );
		auto result = create_srv_from_rgba( pixels, w, h );
		if ( ow )
		{
			*ow = w;
		}
		if ( oh )
		{
			*oh = h;
		}
		return result;
	}
	std::shared_ptr<texture> load_svg( std::span<const std::byte> data, float scale, int* ow, int* oh, bool mipmaps )
	{
		if ( scale <= 0 )
		{
			return { };
		}
		std::string copy( reinterpret_cast<const char*>( data.data( ) ), data.size( ) );
		std::unique_ptr<NSVGimage, decltype( &nsvgDelete )> image( nsvgParse( copy.data( ), "px", 96 ), nsvgDelete );
		if ( !image )
		{
			return { };
		}
		int w = static_cast<int>( image->width * scale ), h = static_cast<int>( image->height * scale );
		if ( w <= 0 || h <= 0 || w > 16384 || h > 16384 )
		{
			return { };
		}
		std::unique_ptr<NSVGrasterizer, decltype( &nsvgDeleteRasterizer )> raster( nsvgCreateRasterizer( ),
																				   nsvgDeleteRasterizer );
		if ( !raster )
		{
			return { };
		}
		std::vector<unsigned char> pixels( size_t( w ) * h * 4 );
		nsvgRasterize( raster.get( ), image.get( ), 0, 0, scale, pixels.data( ), w, h, w * 4 );
		if ( ow )
		{
			*ow = w;
		}
		if ( oh )
		{
			*oh = h;
		}
		return create_srv_from_rgba( pixels.data( ), w, h, mipmaps );
	}
	std::shared_ptr<texture> load_svg( const char* text, float scale, int* w, int* h, bool mipmaps )
	{
		return text ? load_svg( std::as_bytes( std::span( text, std::strlen( text ) ) ), scale, w, h, mipmaps ) : nullptr;
	}
	gif_image load_gif( std::span<const std::byte> data )
	{
		gif_image gif;
		int* delays = nullptr;
		int w, h, frames, n;
		auto* pixels = stbi_load_gif_from_memory( reinterpret_cast<const unsigned char*>( data.data( ) ), data.size( ),
												  &delays, &w, &h, &frames, &n, 4 );
		std::unique_ptr<unsigned char, decltype( &stbi_image_free )> holder( pixels, stbi_image_free );
		std::unique_ptr<int, decltype( &stbi_image_free )> delay_holder( delays, stbi_image_free );
		if ( !pixels )
		{
			return gif;
		}
		gif.canvas_w = w;
		gif.canvas_h = h;
		for ( int i = 0; i < frames; i++ )
		{
			auto t = create_srv_from_rgba( pixels + size_t( i ) * w * h * 4, w, h );
			gif.frames.push_back( { t, std::max( delays[ i ] / 1000.f, .01f ), 0, 0, w, h, 0 } );
			gif.composited.push_back( t );
		}
		return gif;
	}
} // namespace xdraw

#include <external/imgui/imgui.h>
#include <external/imgui/imgui_internal.h>
#include <external/imgui/backends/imgui_impl_vulkan.h>
namespace xdraw {
	namespace {
		struct blur_callback_context {
			VkCommandBuffer command;
			const VkRenderPassBeginInfo* pass;
			VkImage image;
			VkImageLayout layout;
		};
		void refresh_panel_blur( const ImDrawList*, const ImDrawCmd* draw )
		{
			const auto& context = *static_cast<const blur_callback_context*>( draw->UserCallbackData );

			vkCmdEndRenderPass( context.command );
			record_background_blur( context.command, context.image, context.pass->renderArea.extent, context.layout );
			vkCmdBeginRenderPass( context.command, context.pass, VK_SUBPASS_CONTENTS_INLINE );
		}
	} // namespace
	void render( VkCommandBuffer command, const VkRenderPassBeginInfo* resume_pass, VkImage background,
				 VkImageLayout background_layout )
	{
		blur_callback_context context{ command, resume_pass, background, background_layout };
		const bool refresh_blur = resume_pass && background && background_blur_texture( );
		ImDrawData data{ };
		data.Valid = true;
		data.DisplaySize = { float( detail::g.width ), float( detail::g.height ) };
		data.FramebufferScale = { 1, 1 };
		// Reuse persistent ImDrawList buffers across frames to eliminate per-frame heap churn.
		static thread_local auto pool_ptr = std::make_unique<std::vector<std::unique_ptr<ImDrawList>>>( );
		auto& pool = *pool_ptr;
		std::size_t pool_used = 0;
		auto acquire_list = [ & ]( ) -> ImDrawList* {
			ImDrawListSharedData* shared = ImGui::GetDrawListSharedData( );
			if ( pool_used >= pool.size( ) )
			{
				pool.push_back( std::make_unique<ImDrawList>( shared ) );
			}
			auto* list = pool[ pool_used++ ].get( );
			list->_Data = shared;
			list->VtxBuffer.Size = 0;
			list->IdxBuffer.Size = 0;
			list->CmdBuffer.Size = 0;
			list->Flags = shared ? shared->InitialFlags : ImDrawListFlags_None;
			return list;
		};
		auto append = [ & ]( const draw_list* source, bool panels = true ) {
			if ( source->indices.empty( ) )
			{
				return;
			}
			auto* dest = acquire_list( );
			dest->VtxBuffer.resize( static_cast<int>( source->vertices.size( ) ) );
			dest->IdxBuffer.resize( static_cast<int>( source->indices.size( ) ) );
			for ( size_t i = 0; i < source->vertices.size( ); i++ )
			{
				const auto& v = source->vertices[ i ];
				dest->VtxBuffer[ static_cast<int>( i ) ] = { { v.pos[ 0 ], v.pos[ 1 ] }, { v.uv[ 0 ], v.uv[ 1 ] }, v.col.val };
			}

			std::memcpy( dest->IdxBuffer.Data, source->indices.data( ), source->indices.size( ) * sizeof( uint32_t ) );
			bool blur_stale = true;
			for ( const auto& cmd : source->commands )
			{
				if ( !cmd.idx_count || !cmd.texture )
				{
					continue;
				}
				const bool is_blur = cmd.texture == background_blur_texture( );
				if ( panels && refresh_blur && is_blur && blur_stale )
				{
					ImDrawCmd callback{ };
					callback.UserCallback = refresh_panel_blur;
					callback.UserCallbackData = &context;
					dest->CmdBuffer.push_back( callback );
					callback.UserCallback = ImDrawCallback_ResetRenderState;
					callback.UserCallbackData = nullptr;
					dest->CmdBuffer.push_back( callback );
				}
				blur_stale = !is_blur;
				ImDrawCmd c{ };
				c.ElemCount = cmd.idx_count;
				c.IdxOffset = cmd.idx_offset;
				c.TextureId = reinterpret_cast<ImTextureID>( cmd.texture->descriptor );
				c.ClipRect = cmd.has_scissor
								 ? ImVec4( cmd.scissor.left, cmd.scissor.top, cmd.scissor.right, cmd.scissor.bottom )
								 : ImVec4( 0, 0, data.DisplaySize.x, data.DisplaySize.y );
				dest->CmdBuffer.push_back( c );
			}
			data.CmdLists.push_back( dest );
			data.CmdListsCount = data.CmdLists.Size;
			data.TotalVtxCount += dest->VtxBuffer.Size;
			data.TotalIdxCount += dest->IdxBuffer.Size;
		};
		auto callback = [ & ]( ImDrawCallback function, void* user ) {
			auto* dest = acquire_list( );
			ImDrawCmd marker{ };
			marker.UserCallback = function;
			marker.UserCallbackData = user;
			dest->CmdBuffer.push_back( marker );
			data.CmdLists.push_back( dest );
			data.CmdListsCount = data.CmdLists.Size;
		};
		const bool has_glow =
			std::ranges::any_of( detail::g.glow_lists, []( const auto& list ) { return !list.indices.empty( ); } );
		glow_callback_context glow_context{ command, resume_pass };
		if ( has_glow )
		{
			if ( !resume_pass )
			{
				throw std::runtime_error( "xdraw glow requires a resume render pass" );
			}
			prepare_glow( resume_pass->renderPass, { unsigned( detail::g.width ), unsigned( detail::g.height ) } );
			callback( begin_glow, &glow_context );
			for ( const auto& source : detail::g.glow_lists )
			{
				append( &source, false );
			}
			callback( composite_glow, &glow_context );
			draw_list composite;
			composite.image( 0, 0, float( detail::g.width ), float( detail::g.height ), glow_texture( ) );
			append( &composite );
			callback( ImDrawCallback_ResetRenderState, nullptr );
		}
		for ( const auto& source : detail::g.lists )
		{
			append( &source );
		}
		ImGui_ImplVulkan_RenderDrawData( &data, command );
	}
} // namespace xdraw
