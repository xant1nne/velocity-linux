#include <core/systems/lua/lua_internal.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/rendering/rendering.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace velocity::lua::detail {

	namespace {
		constexpr double k_pi = 3.14159265358979323846;
		constexpr double k_deg2rad = k_pi / 180.0;

		xdraw::draw_list& active_dl( )
		{
			return xdraw::get( xdraw::layer::middle );
		}

		std::pair<float, float> apply_rotation( const script_instance* script, float x, float y )
		{
			if ( !script || script->rotation_stack.empty( ) ) return { x, y };
			for ( auto it = script->rotation_stack.rbegin( ); it != script->rotation_stack.rend( ); ++it )
			{
				const float c = it->cosine, s = it->sine;
				const float dx = x - it->cx;
				const float dy = y - it->cy;
				x = it->cx + dx * c - dy * s;
				y = it->cy + dx * s + dy * c;
			}
			return { x, y };
		}

		xdraw::font* resolve_font_arg( lua_State* L, int idx )
		{
			if ( lua_type( L, idx ) == LUA_TUSERDATA )
			{
				if ( auto* ud = static_cast<lua_font_ud*>( luaL_checkudata( L, idx, k_font_mt ) ) )
				{
					if ( ud->font ) return ud->font;
				}
			}
			if ( lua_isnumber( L, idx ) )
			{
				const int id = static_cast<int>( lua_tointeger( L, idx ) );
				switch ( id )
				{
				case 2:
					if ( rendering::g_fonts.smallest_pixel7[ rendering::fonts::size::petite ] )
						return rendering::g_fonts.smallest_pixel7[ rendering::fonts::size::petite ];
					return rendering::g_fonts.inter_medium[ rendering::fonts::size::petite ];
				case 3:
					if ( rendering::g_fonts.mono[ rendering::fonts::size::normal ] )
						return rendering::g_fonts.mono[ rendering::fonts::size::normal ];
					return xdraw::primary_font( );
				case 4:
					if ( rendering::g_fonts.inter_bold[ rendering::fonts::size::normal ] )
						return rendering::g_fonts.inter_bold[ rendering::fonts::size::normal ];
					return xdraw::primary_font( );
				default:
					if ( rendering::g_fonts.inter_medium[ rendering::fonts::size::normal ] )
						return rendering::g_fonts.inter_medium[ rendering::fonts::size::normal ];
					return xdraw::primary_font( );
				}
			}
			return xdraw::primary_font( );
		}

		std::vector<std::byte> read_file_bytes( const std::filesystem::path& path )
		{
			std::ifstream in( path, std::ios::binary | std::ios::ate );
			if ( !in ) return {};
			const auto sz = in.tellg( );
			if ( sz <= 0 || sz > 32 * 1024 * 1024 ) return {};
			std::vector<std::byte> buf( static_cast<std::size_t>( sz ) );
			in.seekg( 0 );
			if ( !in.read( reinterpret_cast<char*>( buf.data( ) ), sz ) ) return {};
			return buf;
		}

		std::filesystem::path find_system_font( const std::string& name )
		{
			if ( std::filesystem::exists( name ) ) return name;
			const std::string lower_name = [&] {
				std::string s = name;
				for ( char& c : s )
					if ( c >= 'A' && c <= 'Z' ) c = static_cast<char>( c - 'A' + 'a' );
				return s;
			}( );

			const std::vector<std::filesystem::path> roots{
				"/usr/share/fonts",
				"/usr/local/share/fonts"
			};
			for ( const auto& root : roots )
			{
				std::error_code ec;
				if ( !std::filesystem::exists( root, ec ) ) continue;
				for ( std::filesystem::recursive_directory_iterator it( root, std::filesystem::directory_options::skip_permission_denied, ec ), end;
					  !ec && it != end; it.increment( ec ) )
				{
					if ( !it->is_regular_file( ec ) || ec ) continue;
					const auto ext = it->path( ).extension( ).string( );
					if ( ext != ".ttf" && ext != ".otf" ) continue;
					std::string stem = it->path( ).stem( ).string( );
					for ( char& c : stem )
						if ( c >= 'A' && c <= 'Z' ) c = static_cast<char>( c - 'A' + 'a' );
					if ( stem.find( lower_name ) != std::string::npos ) return it->path( );
				}
			}
			return {};
		}

		std::vector<float>& collect_poly_points( lua_State* L, int start_idx )
		{
			auto* script = get_script( L );
			if ( !script ) luaL_error( L, "missing script state" );
			auto& out = script->draw_points;
			out.clear( );
			const auto append = [&]( const lua_vec3& v ) {
				const auto [ x, y ] = apply_rotation( script, static_cast<float>( v.x ), static_cast<float>( v.y ) );
				if ( !std::isfinite( x ) || !std::isfinite( y ) ) luaL_error( L, "invalid point" );
				out.push_back( x );
				out.push_back( y );
			};
			const int top = lua_gettop( L );
			std::size_t remaining = 16384;
			for ( int i = start_idx; i <= top; ++i )
			{
				const bool table = lua_istable( L, i );
				const std::size_t count = table ? lua_objlen( L, i ) : 1;
				if ( count > remaining ) luaL_error( L, "too many polygon points" );
				remaining -= count;
				if ( !table )
				{
					if ( auto* v = opt_vec3( L, i ) ) append( *v );
					continue;
				}
				for ( int k = 1; k <= static_cast<int>( count ); ++k )
				{
					lua_rawgeti( L, i, k );
					if ( auto* v = opt_vec3( L, -1 ) ) append( *v );
					lua_pop( L, 1 );
				}
			}
			return out;
		}

		// --- FontObject userdata ---
		int font_gc( lua_State* L )
		{
			auto* ud = static_cast<lua_font_ud*>( luaL_checkudata( L, 1, k_font_mt ) );
			ud->~lua_font_ud( );
			return 0;
		}

		int font_set_size( lua_State* L )
		{
			auto* ud = static_cast<lua_font_ud*>( luaL_checkudata( L, 1, k_font_mt ) );
			float sz = ud->size;
			if ( auto* v = opt_vec3( L, 2 ) )
				sz = static_cast<float>( v->y > 0.0 ? v->y : v->x );
			else
				sz = static_cast<float>( luaL_checknumber( L, 2 ) );
			sz = std::clamp( sz, 6.0f, 128.0f );
			if ( !ud->source_path.empty( ) && std::abs( sz - ud->size ) > 0.25f )
			{
				const auto bytes = read_file_bytes( ud->source_path );
				if ( !bytes.empty( ) )
				{
					if ( auto* f = xdraw::load_font( bytes, sz ) )
					{
						ud->font = f;
						ud->size = sz;
					}
				}
			}
			return 0;
		}

		int font_index( lua_State* L )
		{
			auto* ud = static_cast<lua_font_ud*>( luaL_checkudata( L, 1, k_font_mt ) );
			const char* key = luaL_checkstring( L, 2 );
			if ( std::strcmp( key, "set_size" ) == 0 ) { lua_pushcfunction( L, font_set_size ); return 1; }
			if ( std::strcmp( key, "height" ) == 0 ) { lua_pushnumber( L, ud->font ? ud->font->line_height : ud->size ); return 1; }
			if ( std::strcmp( key, "width" ) == 0 ) { lua_pushnumber( L, ud->size * 0.5f ); return 1; }
			if ( std::strcmp( key, "spacing" ) == 0 ) { lua_pushnumber( L, 0.0 ); return 1; }
			lua_pushnil( L );
			return 1;
		}

		// --- ImgObject userdata ---
		int img_gc( lua_State* L )
		{
			auto* ud = static_cast<lua_img_ud*>( luaL_checkudata( L, 1, k_img_mt ) );
			ud->~lua_img_ud( );
			return 0;
		}

		int img_index( lua_State* L )
		{
			auto* ud = static_cast<lua_img_ud*>( luaL_checkudata( L, 1, k_img_mt ) );
			const char* key = luaL_checkstring( L, 2 );
			if ( std::strcmp( key, "width" ) == 0 ) { lua_pushinteger( L, ud->width ); return 1; }
			if ( std::strcmp( key, "height" ) == 0 ) { lua_pushinteger( L, ud->height ); return 1; }
			if ( std::strcmp( key, "resolution" ) == 0 ) { lua_pushinteger( L, ud->width * ud->height ); return 1; }
			lua_pushnil( L );
			return 1;
		}

		int push_img_userdata( lua_State* L, std::shared_ptr<xdraw::texture> tex, int w, int h )
		{
			if ( !tex )
			{
				lua_pushnil( L );
				return 1;
			}
			if ( auto* s = get_script( L ) )
			{
				s->owned_textures.push_back( tex );
			}
			auto* mem = lua_newuserdata( L, sizeof( lua_img_ud ) );
			new ( mem ) lua_img_ud{ std::move( tex ), w, h };
			luaL_getmetatable( L, k_img_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		// --- render.* functions ---
		int l_screen_size( lua_State* L )
		{
			const auto [ w, h ] = xdraw::viewport_size( );
			push_vec3( L, static_cast<double>( w ), static_cast<double>( h ), 0.0 );
			return 1;
		}

		int l_camera_position( lua_State* L )
		{
			const auto& cam = velocity::game::visual_camera;
			push_vec3( L, cam.origin.x, cam.origin.y, cam.origin.z );
			return 1;
		}

		int l_camera_angles( lua_State* L )
		{
			const auto& cam = velocity::game::visual_camera;
			push_vec3( L, cam.angles.x, cam.angles.y, cam.angles.z );
			return 1;
		}

		int l_world_to_screen( lua_State* L )
		{
			const auto* pos = check_vec3( L, 1 );
			const auto res = project_world_to_screen( *pos );
			if ( !res )
			{
				lua_pushnil( L );
				return 1;
			}
			push_vec3( L, res->x, res->y, 0.0 );
			return 1;
		}

		int l_get_offscreen( lua_State* L )
		{
			const auto* pos = check_vec3( L, 1 );
			const double radius_pct = std::max( 0.0, luaL_optnumber( L, 2, 0.35 ) );
			const auto [ sw, sh ] = xdraw::viewport_size( );
			const auto& cam = velocity::game::visual_camera;
			if ( !cam.valid || sw <= 0 || sh <= 0 )
			{
				lua_pushnil( L );
				return 1;
			}
			const auto proj = cam.project_full( math::vector3{
				static_cast<float>( pos->x ), static_cast<float>( pos->y ), static_cast<float>( pos->z ) } );
			const bool in_fov = proj.on_screen && proj.screen.x >= 0.0f && proj.screen.x <= static_cast<float>( sw ) &&
								proj.screen.y >= 0.0f && proj.screen.y <= static_cast<float>( sh );
			const double cx = sw * 0.5;
			const double cy = sh * 0.5;
			if ( in_fov )
			{
				const double ang = std::atan2( proj.screen.y - cy, proj.screen.x - cx ) * ( 180.0 / k_pi );
				push_vec3( L, proj.screen.x, proj.screen.y, 0.0 );
				lua_pushnumber( L, ang );
				lua_pushboolean( L, 0 );
				return 3;
			}
			double dx = pos->x - cam.origin.x;
			double dy = pos->y - cam.origin.y;
			const double yaw_to = std::atan2( dy, dx );
			const double cam_yaw = cam.angles.y * k_deg2rad;
			const double rel = cam_yaw - yaw_to;
			const double rad_x = ( sw * 0.5 ) * radius_pct;
			const double rad_y = ( sh * 0.5 ) * radius_pct;
			const double ox = cx + std::sin( rel ) * rad_x;
			const double oy = cy - std::cos( rel ) * rad_y;
			const double rot_deg = ( rel * ( 180.0 / k_pi ) ) - 90.0;
			push_vec3( L, ox, oy, 0.0 );
			lua_pushnumber( L, rot_deg );
			lua_pushboolean( L, 1 );
			return 3;
		}

		int l_get_scale( lua_State* L )
		{
			lua_pushnumber( L, 1.0 );
			return 1;
		}

		int l_load_font( lua_State* L )
		{
			const char* name = luaL_checkstring( L, 1 );
			float size = 14.0f;
			if ( auto* v = opt_vec3( L, 2 ) )
				size = static_cast<float>( v->y > 0.0 ? v->y : v->x );
			else
				size = static_cast<float>( luaL_optnumber( L, 2, 14.0 ) );
			size = std::clamp( size, 6.0f, 128.0f );
			const char* flags = luaL_optstring( L, 3, "" );

			xdraw::font* loaded = nullptr;
			std::string src_path;
			if ( const auto found = find_system_font( name ); !found.empty( ) )
			{
				const auto bytes = read_file_bytes( found );
				if ( !bytes.empty( ) )
				{
					loaded = xdraw::load_font( bytes, size );
					src_path = found.string( );
				}
			}
			if ( !loaded )
			{
				loaded = rendering::g_fonts.inter_medium[ rendering::fonts::size::normal ]
							 ? rendering::g_fonts.inter_medium[ rendering::fonts::size::normal ]
							 : xdraw::primary_font( );
			}
			auto* mem = lua_newuserdata( L, sizeof( lua_font_ud ) );
			new ( mem ) lua_font_ud{ loaded, std::move( src_path ), size, flags };
			luaL_getmetatable( L, k_font_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		int l_measure_text( lua_State* L )
		{
			xdraw::font* f = resolve_font_arg( L, 1 );
			const char* text = nullptr;
			if ( lua_gettop( L ) >= 3 )
				text = luaL_checkstring( L, 3 );
			else
				text = luaL_checkstring( L, 2 );
			const auto [ w, h ] = xdraw::measure_text( text, f );
			push_vec3( L, w, h, 0.0 );
			return 1;
		}

		int l_load_image( lua_State* L )
		{
			std::size_t len = 0;
			const char* data = luaL_checklstring( L, 1, &len );
			int w = 0, h = 0;
			if ( len >= 4 && ( std::memcmp( data, "<svg", 4 ) == 0 || std::string_view( data, std::min<std::size_t>( len, 64 ) ).find( "<svg" ) != std::string_view::npos ) )
			{
				auto tex = xdraw::load_svg( std::span( reinterpret_cast<const std::byte*>( data ), len ), 1.0f, &w, &h );
				return push_img_userdata( L, std::move( tex ), w, h );
			}
			auto tex = xdraw::load_texture( std::span( reinterpret_cast<const std::byte*>( data ), len ), &w, &h );
			return push_img_userdata( L, std::move( tex ), w, h );
		}

		int l_load_image_rgba( lua_State* L )
		{
			std::size_t len = 0;
			const char* data = luaL_checklstring( L, 1, &len );
			const auto* sz = check_vec3( L, 2 );
			const int w = static_cast<int>( sz->x );
			const int h = static_cast<int>( sz->y );
			if ( w <= 0 || h <= 0 || len < static_cast<std::size_t>( w ) * static_cast<std::size_t>( h ) * 4 )
			{
				lua_pushnil( L );
				return 1;
			}
			auto tex = xdraw::create_srv_from_rgba( reinterpret_cast<const std::uint8_t*>( data ), w, h, true );
			return push_img_userdata( L, std::move( tex ), w, h );
		}

		int l_load_image_from_file( lua_State* L )
		{
			const char* path_str = luaL_checkstring( L, 1 );
			const auto bytes = read_file_bytes( path_str );
			if ( bytes.empty( ) )
			{
				lua_pushnil( L );
				return 1;
			}
			int w = 0, h = 0;
			const std::string ext = std::filesystem::path( path_str ).extension( ).string( );
			std::shared_ptr<xdraw::texture> tex;
			if ( ext == ".svg" )
				tex = xdraw::load_svg( bytes, 1.0f, &w, &h );
			else
				tex = xdraw::load_texture( bytes, &w, &h );
			return push_img_userdata( L, std::move( tex ), w, h );
		}

		// --- Draw functions ---
		int l_line( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const auto* c = check_color( L, 3 );
			const float thick = static_cast<float>( luaL_optnumber( L, 4, 1.0 ) );
			const auto* script = get_script( L );
			auto [ x0, y0 ] = apply_rotation( script, static_cast<float>( a->x ), static_cast<float>( a->y ) );
			auto [ x1, y1 ] = apply_rotation( script, static_cast<float>( b->x ), static_cast<float>( b->y ) );
			active_dl( ).line( x0, y0, x1, y1, c->to_xdraw( ), thick );
			return 0;
		}

		int l_rect( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const auto* c = check_color( L, 3 );
			const float rounding = static_cast<float>( luaL_optnumber( L, 4, 0.0 ) );
			const bool no_clamp = lua_toboolean( L, 5 ) != 0;
			float x0 = static_cast<float>( a->x ), y0 = static_cast<float>( a->y );
			float x1 = static_cast<float>( b->x ), y1 = static_cast<float>( b->y );
			if ( !no_clamp )
			{
				if ( x1 < x0 ) std::swap( x0, x1 );
				if ( y1 < y0 ) std::swap( y0, y1 );
			}
			auto* script = get_script( L );
			if ( script && !script->rotation_stack.empty( ) )
			{
				auto [ p0x, p0y ] = apply_rotation( script, x0, y0 );
				auto [ p1x, p1y ] = apply_rotation( script, x1, y0 );
				auto [ p2x, p2y ] = apply_rotation( script, x1, y1 );
				auto [ p3x, p3y ] = apply_rotation( script, x0, y1 );
				const float pts[ 8 ]{ p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y };
				active_dl( ).convex_filled( pts, c->to_xdraw( ) );
				return 0;
			}
			const float w = x1 - x0, h = y1 - y0;
			if ( rounding > 0.0f )
				active_dl( ).rect_filled( x0, y0, w, h, c->to_xdraw( ), xdraw::corner_radius{ rounding } );
			else
				active_dl( ).rect_filled( x0, y0, w, h, c->to_xdraw( ) );
			return 0;
		}

		int l_rect_outline( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const auto* c = check_color( L, 3 );
			const float thick = static_cast<float>( luaL_optnumber( L, 4, 1.0 ) );
			const float rounding = static_cast<float>( luaL_optnumber( L, 5, 0.0 ) );
			const bool no_clamp = lua_toboolean( L, 6 ) != 0;
			float x0 = static_cast<float>( a->x ), y0 = static_cast<float>( a->y );
			float x1 = static_cast<float>( b->x ), y1 = static_cast<float>( b->y );
			if ( !no_clamp )
			{
				if ( x1 < x0 ) std::swap( x0, x1 );
				if ( y1 < y0 ) std::swap( y0, y1 );
			}
			if ( rounding > 0.0f )
				active_dl( ).rect( x0, y0, x1 - x0, y1 - y0, c->to_xdraw( ), xdraw::corner_radius{ rounding }, thick );
			else
				active_dl( ).rect( x0, y0, x1 - x0, y1 - y0, c->to_xdraw( ), thick );
			return 0;
		}

		int l_gradient( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const auto* tl = check_color( L, 3 );
			const auto* tr = check_color( L, 4 );
			const auto* bl = check_color( L, 5 );
			const auto* br = check_color( L, 6 );
			const float rounding = static_cast<float>( luaL_optnumber( L, 7, 0.0 ) );
			const float x = static_cast<float>( std::min( a->x, b->x ) );
			const float y = static_cast<float>( std::min( a->y, b->y ) );
			const float w = static_cast<float>( std::abs( b->x - a->x ) );
			const float h = static_cast<float>( std::abs( b->y - a->y ) );
			// Note: xdraw::rect_filled_gradient order is (tl, tr, br, bl)
			if ( rounding > 0.0f )
				active_dl( ).rect_filled_gradient( x, y, w, h, tl->to_xdraw( ), tr->to_xdraw( ), br->to_xdraw( ), bl->to_xdraw( ),
												   xdraw::corner_radius{ rounding } );
			else
				active_dl( ).rect_filled_gradient( x, y, w, h, tl->to_xdraw( ), tr->to_xdraw( ), br->to_xdraw( ), bl->to_xdraw( ) );
			return 0;
		}

		int l_blur( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			( void )luaL_optnumber( L, 3, 1.0 ); // strength
			const double alpha = std::clamp( luaL_optnumber( L, 4, 1.0 ), 0.0, 1.0 );
			const float rounding = static_cast<float>( luaL_optnumber( L, 5, 0.0 ) );
			const float x = static_cast<float>( std::min( a->x, b->x ) );
			const float y = static_cast<float>( std::min( a->y, b->y ) );
			const float w = static_cast<float>( std::abs( b->x - a->x ) );
			const float h = static_cast<float>( std::abs( b->y - a->y ) );
			const auto tint = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( alpha * 255.0 ) };
			if ( rounding > 0.0f )
				active_dl( ).rect_filled_blurred( x, y, w, h, xdraw::corner_radius{ rounding }, tint );
			else
				active_dl( ).rect_filled_blurred( x, y, w, h, tint );
			return 0;
		}

		int l_shadow( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const auto* col = check_color( L, 3 );
			const float thick = static_cast<float>( std::clamp( luaL_optnumber( L, 4, 12.0 ), 1.0, 48.0 ) );
			const float offset = static_cast<float>( luaL_optnumber( L, 5, 0.0 ) );
			const float rounding = static_cast<float>( luaL_optnumber( L, 6, 0.0 ) );
			const float x = static_cast<float>( std::min( a->x, b->x ) ) + offset;
			const float y = static_cast<float>( std::min( a->y, b->y ) ) + offset;
			const float w = static_cast<float>( std::abs( b->x - a->x ) );
			const float h = static_cast<float>( std::abs( b->y - a->y ) );
			auto& dl = active_dl( );
			constexpr int k_steps = 4;
			for ( int i = k_steps; i >= 1; --i )
			{
				const float t = static_cast<float>( i ) / static_cast<float>( k_steps );
				const float pad = thick * t;
				auto c = col->to_xdraw( );
				c.a = static_cast<std::uint8_t>( c.a * ( 1.0f - t ) * 0.45f );
				dl.rect_filled( x - pad, y - pad, w + pad * 2.0f, h + pad * 2.0f, c,
								xdraw::corner_radius{ rounding + pad * 0.5f } );
			}
			return 0;
		}

		int l_poly( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			auto& pts = collect_poly_points( L, 2 );
			if ( pts.size( ) >= 6 ) active_dl( ).convex_filled( pts, c->to_xdraw( ) );
			return 0;
		}

		int l_poly_line( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			auto& pts = collect_poly_points( L, 2 );
			if ( pts.size( ) >= 4 ) active_dl( ).polyline( pts, c->to_xdraw( ), false, 1.0f );
			return 0;
		}

		int l_poly_blur( lua_State* L )
		{
			const double opacity = std::clamp( luaL_optnumber( L, 1, 1.0 ), 0.0, 1.0 );
			( void )luaL_optnumber( L, 2, 1.0 );
			auto& pts = collect_poly_points( L, 3 );
			if ( pts.size( ) >= 6 )
				active_dl( ).convex_filled_blurred( pts, xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( opacity * 255.0 ) } );
			return 0;
		}

		int l_circle( lua_State* L )
		{
			const auto* p = check_vec3( L, 1 );
			const auto* c = check_color( L, 2 );
			const float radius = static_cast<float>( luaL_checknumber( L, 3 ) );
			const double start_deg = luaL_optnumber( L, 4, 0.0 );
			const double pct = std::clamp( luaL_optnumber( L, 5, 1.0 ), 0.0, 1.0 );
			if ( radius <= 0.0f || pct <= 0.0 ) return 0;
			auto [ cx, cy ] = apply_rotation( get_script( L ), static_cast<float>( p->x ), static_cast<float>( p->y ) );
			if ( pct >= 0.999 )
			{
				active_dl( ).circle_filled( cx, cy, radius, c->to_xdraw( ) );
				return 0;
			}
			const int segs = std::max( 8, static_cast<int>( std::ceil( 48.0 * pct ) ) );
			std::vector<float> pts;
			pts.reserve( static_cast<std::size_t>( segs + 2 ) * 2 );
			pts.push_back( cx );
			pts.push_back( cy );
			for ( int i = 0; i <= segs; ++i )
			{
				const double a = ( start_deg + 360.0 * pct * ( static_cast<double>( i ) / segs ) ) * k_deg2rad;
				pts.push_back( cx + static_cast<float>( std::cos( a ) ) * radius );
				pts.push_back( cy + static_cast<float>( std::sin( a ) ) * radius );
			}
			active_dl( ).convex_filled( pts, c->to_xdraw( ) );
			return 0;
		}

		int l_circle_outline( lua_State* L )
		{
			const auto* p = check_vec3( L, 1 );
			const auto* c = check_color( L, 2 );
			const float radius = static_cast<float>( luaL_checknumber( L, 3 ) );
			const double start_deg = luaL_optnumber( L, 4, 0.0 );
			const double pct = std::clamp( luaL_optnumber( L, 5, 1.0 ), 0.0, 1.0 );
			const float thick = static_cast<float>( luaL_optnumber( L, 6, 1.0 ) );
			if ( radius <= 0.0f || pct <= 0.0 ) return 0;
			auto [ cx, cy ] = apply_rotation( get_script( L ), static_cast<float>( p->x ), static_cast<float>( p->y ) );
			if ( pct >= 0.999 )
			{
				active_dl( ).circle( cx, cy, radius, c->to_xdraw( ), thick );
				return 0;
			}
			const int segs = std::max( 8, static_cast<int>( std::ceil( 48.0 * pct ) ) );
			std::vector<float> pts;
			pts.reserve( static_cast<std::size_t>( segs + 1 ) * 2 );
			for ( int i = 0; i <= segs; ++i )
			{
				const double a = ( start_deg + 360.0 * pct * ( static_cast<double>( i ) / segs ) ) * k_deg2rad;
				pts.push_back( cx + static_cast<float>( std::cos( a ) ) * radius );
				pts.push_back( cy + static_cast<float>( std::sin( a ) ) * radius );
			}
			active_dl( ).polyline( pts, c->to_xdraw( ), false, thick );
			return 0;
		}

		int l_circle_gradient( lua_State* L )
		{
			const auto* p = check_vec3( L, 1 );
			const auto* col_out = check_color( L, 2 );
			const auto* col_in = check_color( L, 3 );
			const float radius = static_cast<float>( luaL_checknumber( L, 4 ) );
			const double start_deg = luaL_optnumber( L, 5, 0.0 );
			const double pct = std::clamp( luaL_optnumber( L, 6, 1.0 ), 0.0, 1.0 );
			if ( radius <= 0.0f || pct <= 0.0 ) return 0;
			auto [ cx, cy ] = apply_rotation( get_script( L ), static_cast<float>( p->x ), static_cast<float>( p->y ) );
			auto& dl = active_dl( );
			dl.ensure_cmd( nullptr );
			const int segs = std::max( 12, static_cast<int>( std::ceil( 48.0 * pct ) ) );
			const auto c_in = col_in->to_xdraw( );
			const auto c_out = col_out->to_xdraw( );
			const auto center_idx = dl.emit_vtx( cx, cy, 0.0f, 0.0f, c_in );
			std::uint32_t prev_idx = 0;
			for ( int i = 0; i <= segs; ++i )
			{
				const double a = ( start_deg + 360.0 * pct * ( static_cast<double>( i ) / segs ) ) * k_deg2rad;
				const auto idx = dl.emit_vtx(
					cx + static_cast<float>( std::cos( a ) ) * radius,
					cy + static_cast<float>( std::sin( a ) ) * radius, 0.0f, 0.0f, c_out );
				if ( i > 0 ) dl.emit_idx( center_idx, prev_idx, idx );
				prev_idx = idx;
			}
			return 0;
		}

		int l_circle_3d_impl( lua_State* L, bool outline_only )
		{
			const auto* p = check_vec3( L, 1 );
			const auto* c = check_color( L, 2 );
			const double radius = luaL_checknumber( L, 3 );
			const double start_deg = luaL_optnumber( L, 4, 0.0 );
			const double pct = std::clamp( luaL_optnumber( L, 5, 1.0 ), 0.0, 1.0 );
			const bool draw_outline = outline_only ? true : ( lua_toboolean( L, 6 ) != 0 );
			const float thick = outline_only ? static_cast<float>( luaL_optnumber( L, 6, 1.5 ) ) : 1.5f;
			if ( radius <= 0.0 || pct <= 0.0 ) return 0;
			const int segs = std::max( 12, static_cast<int>( std::ceil( 48.0 * pct ) ) );
			std::vector<float> pts;
			pts.reserve( static_cast<std::size_t>( segs + 1 ) * 2 );
			for ( int i = 0; i <= segs; ++i )
			{
				const double a = ( start_deg + 360.0 * pct * ( static_cast<double>( i ) / segs ) ) * k_deg2rad;
				const auto s = project_world_to_screen( { p->x + std::cos( a ) * radius, p->y + std::sin( a ) * radius, p->z } );
				if ( !s ) continue;
				pts.push_back( static_cast<float>( s->x ) );
				pts.push_back( static_cast<float>( s->y ) );
			}
			if ( pts.size( ) < 4 ) return 0;
			if ( !outline_only && pts.size( ) >= 6 )
			{
				active_dl( ).convex_filled( pts, c->to_xdraw( ) );
			}
			if ( draw_outline )
			{
				active_dl( ).polyline( pts, c->to_xdraw( ), pct >= 0.999, thick );
			}
			return 0;
		}

		int l_circle_3d( lua_State* L ) { return l_circle_3d_impl( L, false ); }
		int l_circle_3d_outline( lua_State* L ) { return l_circle_3d_impl( L, true ); }

		int l_text( lua_State* L )
		{
			xdraw::font* f = resolve_font_arg( L, 1 );
			const auto* pos = check_vec3( L, 2 );
			const auto* col = check_color( L, 3 );
			const char* flags = lua_isstring( L, 4 ) ? lua_tostring( L, 4 ) : "";

			std::string text;
			const int top = lua_gettop( L );
			for ( int i = 5; i <= top; ++i )
			{
				if ( lua_isstring( L, i ) )
					text += lua_tostring( L, i );
				else if ( lua_isboolean( L, i ) )
					text += lua_toboolean( L, i ) ? "true" : "false";
				else if ( !lua_isnil( L, i ) )
				{
					lua_getglobal( L, "tostring" );
					lua_pushvalue( L, i );
					if ( lua_pcall( L, 1, 1, 0 ) == 0 && lua_isstring( L, -1 ) )
						text += lua_tostring( L, -1 );
					lua_pop( L, 1 );
				}
			}
			if ( text.empty( ) ) return 0;

			const std::string_view fl( flags );
			float x = static_cast<float>( pos->x );
			float y = static_cast<float>( pos->y );
			const auto [ tw, th ] = xdraw::measure_text( text, f );
			if ( fl.find( 'c' ) != std::string_view::npos )
			{
				x -= tw * 0.5f;
				y -= th * 0.5f;
			}
			else if ( fl.find( 'r' ) != std::string_view::npos )
			{
				x -= tw;
			}

			xdraw::text_style style = xdraw::text_style::normal;
			if ( fl.find( 'o' ) != std::string_view::npos ) style = xdraw::text_style::outlined;
			else if ( fl.find( 'd' ) != std::string_view::npos ) style = xdraw::text_style::shadowed;

			active_dl( ).text( std::floor( x ), std::floor( y ), text, col->to_xdraw( ), style, f );
			return 0;
		}

		int l_texture( lua_State* L )
		{
			auto* img = static_cast<lua_img_ud*>( luaL_checkudata( L, 1, k_img_mt ) );
			if ( !img->tex ) return 0;
			const auto* pos = check_vec3( L, 2 );
			float w = static_cast<float>( img->width );
			float h = static_cast<float>( img->height );
			xdraw::color tint{ 255, 255, 255, 255 };
			float rounding = 0.0f;

			// Neverlose allows (size, color) OR (color, size)
			for ( int i = 3; i <= std::min( 6, lua_gettop( L ) ); ++i )
			{
				if ( auto* sz = opt_vec3( L, i ) )
				{
					w = static_cast<float>( sz->x );
					h = static_cast<float>( sz->y );
				}
				else if ( auto* c = opt_color( L, i ) )
				{
					tint = c->to_xdraw( );
				}
				else if ( lua_isnumber( L, i ) )
				{
					rounding = static_cast<float>( lua_tonumber( L, i ) );
				}
			}

			if ( rounding > 0.0f )
				active_dl( ).image( static_cast<float>( pos->x ), static_cast<float>( pos->y ), w, h, img->tex.get( ),
									xdraw::corner_radius{ rounding }, tint );
			else
				active_dl( ).image( static_cast<float>( pos->x ), static_cast<float>( pos->y ), w, h, img->tex.get( ), tint );
			return 0;
		}

		int l_push_clip_rect( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const bool intersect = lua_isnoneornil( L, 3 ) ? true : ( lua_toboolean( L, 3 ) != 0 );
			const float x = static_cast<float>( std::min( a->x, b->x ) );
			const float y = static_cast<float>( std::min( a->y, b->y ) );
			const float w = static_cast<float>( std::abs( b->x - a->x ) );
			const float h = static_cast<float>( std::abs( b->y - a->y ) );
			if ( intersect )
				active_dl( ).push_clip( x, y, w, h );
			else
				active_dl( ).push_clip_absolute( x, y, w, h );
			if ( auto* s = get_script( L ) ) ++s->clip_depth;
			return 0;
		}

		int l_pop_clip_rect( lua_State* L )
		{
			auto* s = get_script( L );
			if ( s && s->clip_depth > 0 )
			{
				active_dl( ).pop_clip( );
				--s->clip_depth;
			}
			return 0;
		}

		int l_push_rotation( lua_State* L )
		{
			const float deg = static_cast<float>( luaL_checknumber( L, 1 ) );
			float cx = 0.0f, cy = 0.0f;
			if ( auto* center = opt_vec3( L, 2 ) )
			{
				cx = static_cast<float>( center->x );
				cy = static_cast<float>( center->y );
			}
			else
			{
				const auto [ sw, sh ] = xdraw::viewport_size( );
				cx = sw * 0.5f;
				cy = sh * 0.5f;
			}
			if ( !std::isfinite( deg ) || !std::isfinite( cx ) || !std::isfinite( cy ) )
				return luaL_error( L, "rotation must be finite" );
			if ( auto* s = get_script( L ) )
			{
				if ( s->rotation_stack.size( ) >= 64 ) return luaL_error( L, "rotation stack full" );
				const float rad = static_cast<float>( deg * k_deg2rad );
				s->rotation_stack.push_back( { std::cos( rad ), std::sin( rad ), cx, cy } );
			}
			return 0;
		}

		int l_pop_rotation( lua_State* L )
		{
			if ( auto* s = get_script( L ); s && !s->rotation_stack.empty( ) ) s->rotation_stack.pop_back( );
			return 0;
		}
	} // namespace

	std::optional<lua_vec3> project_world_to_screen( const lua_vec3& world )
	{
		const auto& cam = velocity::game::visual_camera;
		if ( !cam.valid ) return std::nullopt;
		const auto p = cam.project_full( math::vector3{
			static_cast<float>( world.x ), static_cast<float>( world.y ), static_cast<float>( world.z ) } );
		if ( !p.on_screen || !std::isfinite( p.screen.x ) || !std::isfinite( p.screen.y ) ) return std::nullopt;
		return lua_vec3{ p.screen.x, p.screen.y, 0.0 };
	}

	void register_render_module( lua_State* L )
	{
		luaL_newmetatable( L, k_font_mt );
		lua_pushcfunction( L, font_gc ); lua_setfield( L, -2, "__gc" );
		lua_pushcfunction( L, font_index ); lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		luaL_newmetatable( L, k_img_mt );
		lua_pushcfunction( L, img_gc ); lua_setfield( L, -2, "__gc" );
		lua_pushcfunction( L, img_index ); lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		static constexpr luaL_Reg funcs[]{
			{ "screen_size", l_screen_size },
			{ "camera_position", l_camera_position },
			{ "camera_angles", l_camera_angles },
			{ "world_to_screen", l_world_to_screen },
			{ "get_offscreen", l_get_offscreen },
			{ "get_scale", l_get_scale },
			{ "load_font", l_load_font },
			{ "measure_text", l_measure_text },
			{ "load_image", l_load_image },
			{ "load_image_rgba", l_load_image_rgba },
			{ "load_image_from_file", l_load_image_from_file },
			{ "line", l_line },
			{ "rect", l_rect },
			{ "rect_outline", l_rect_outline },
			{ "gradient", l_gradient },
			{ "blur", l_blur },
			{ "shadow", l_shadow },
			{ "poly", l_poly },
			{ "poly_line", l_poly_line },
			{ "poly_blur", l_poly_blur },
			{ "circle", l_circle },
			{ "circle_outline", l_circle_outline },
			{ "circle_gradient", l_circle_gradient },
			{ "circle_3d", l_circle_3d },
			{ "circle_3d_outline", l_circle_3d_outline },
			{ "text", l_text },
			{ "texture", l_texture },
			{ "push_clip_rect", l_push_clip_rect },
			{ "pop_clip_rect", l_pop_clip_rect },
			{ "push_rotation", l_push_rotation },
			{ "pop_rotation", l_pop_rotation },
			{ nullptr, nullptr }
		};

		lua_newtable( L );
		for ( const auto& f : funcs )
		{
			if ( !f.name ) break;
			lua_pushcfunction( L, f.func );
			lua_setfield( L, -2, f.name );
		}
		lua_setglobal( L, "render" );
	}

} // namespace velocity::lua::detail
