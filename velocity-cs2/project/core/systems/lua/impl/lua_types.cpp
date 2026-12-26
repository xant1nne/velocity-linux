#include <core/systems/lua/lua_internal.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace velocity::lua::detail {

	namespace {
		constexpr double k_pi = 3.14159265358979323846;
		constexpr double k_deg2rad = k_pi / 180.0;
		constexpr double k_rad2deg = 180.0 / k_pi;

		int clamp_u8_int( double v )
		{
			if ( !std::isfinite( v ) ) return 0;
			return static_cast<int>( std::lround( std::clamp( v, 0.0, 255.0 ) ) );
		}

		int hex_nibble( char c )
		{
			if ( c >= '0' && c <= '9' ) return c - '0';
			if ( c >= 'a' && c <= 'f' ) return 10 + ( c - 'a' );
			if ( c >= 'A' && c <= 'F' ) return 10 + ( c - 'A' );
			return -1;
		}

		bool hex_byte( std::string_view s, std::size_t off, int& out )
		{
			if ( off + 1 >= s.size( ) ) return false;
			const int hi = hex_nibble( s[ off ] );
			const int lo = hex_nibble( s[ off + 1 ] );
			if ( hi < 0 || lo < 0 ) return false;
			out = ( hi << 4 ) | lo;
			return true;
		}

		// --- Vector metamethods & methods ---
		int vec_index( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			const char* key = luaL_checkstring( L, 2 );
			if ( key[ 0 ] != '\0' && key[ 1 ] == '\0' )
			{
				if ( key[ 0 ] == 'x' ) { lua_pushnumber( L, v->x ); return 1; }
				if ( key[ 0 ] == 'y' ) { lua_pushnumber( L, v->y ); return 1; }
				if ( key[ 0 ] == 'z' ) { lua_pushnumber( L, v->z ); return 1; }
			}
			luaL_getmetatable( L, k_vec_mt );
			lua_getfield( L, -1, "__methods" );
			lua_pushvalue( L, 2 );
			lua_rawget( L, -2 );
			return 1;
		}

		int vec_newindex( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			const char* key = luaL_checkstring( L, 2 );
			const double val = luaL_checknumber( L, 3 );
			if ( key[ 0 ] != '\0' && key[ 1 ] == '\0' )
			{
				if ( key[ 0 ] == 'x' ) { v->x = val; return 0; }
				if ( key[ 0 ] == 'y' ) { v->y = val; return 0; }
				if ( key[ 0 ] == 'z' ) { v->z = val; return 0; }
			}
			return luaL_error( L, "vector has no writable field '%s'", key );
		}

		bool read_vec_or_scalar( lua_State* L, int idx, lua_vec3& out )
		{
			if ( auto* v = opt_vec3( L, idx ) )
			{
				out = *v;
				return true;
			}
			if ( lua_isnumber( L, idx ) )
			{
				const double n = lua_tonumber( L, idx );
				out = { n, n, n };
				return true;
			}
			return false;
		}

		int vec_add( lua_State* L )
		{
			lua_vec3 a{}, b{};
			if ( !read_vec_or_scalar( L, 1, a ) || !read_vec_or_scalar( L, 2, b ) )
				return luaL_error( L, "vector.__add expects vector or number" );
			push_vec3( L, a.x + b.x, a.y + b.y, a.z + b.z );
			return 1;
		}

		int vec_sub( lua_State* L )
		{
			lua_vec3 a{}, b{};
			if ( !read_vec_or_scalar( L, 1, a ) || !read_vec_or_scalar( L, 2, b ) )
				return luaL_error( L, "vector.__sub expects vector or number" );
			push_vec3( L, a.x - b.x, a.y - b.y, a.z - b.z );
			return 1;
		}

		int vec_mul( lua_State* L )
		{
			lua_vec3 a{}, b{};
			if ( !read_vec_or_scalar( L, 1, a ) || !read_vec_or_scalar( L, 2, b ) )
				return luaL_error( L, "vector.__mul expects vector or number" );
			push_vec3( L, a.x * b.x, a.y * b.y, a.z * b.z );
			return 1;
		}

		int vec_div( lua_State* L )
		{
			lua_vec3 a{}, b{};
			if ( !read_vec_or_scalar( L, 1, a ) || !read_vec_or_scalar( L, 2, b ) )
				return luaL_error( L, "vector.__div expects vector or number" );
			push_vec3( L, b.x != 0.0 ? a.x / b.x : 0.0, b.y != 0.0 ? a.y / b.y : 0.0, b.z != 0.0 ? a.z / b.z : 0.0 );
			return 1;
		}

		int vec_unm( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			push_vec3( L, -v->x, -v->y, -v->z );
			return 1;
		}

		int vec_eq( lua_State* L )
		{
			const auto* a = opt_vec3( L, 1 );
			const auto* b = opt_vec3( L, 2 );
			const bool eq = a && b && std::abs( a->x - b->x ) < 1e-6 && std::abs( a->y - b->y ) < 1e-6 &&
							std::abs( a->z - b->z ) < 1e-6;
			lua_pushboolean( L, eq ? 1 : 0 );
			return 1;
		}

		int vec_tostring( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			char buf[ 96 ];
			std::snprintf( buf, sizeof( buf ), "vector(%.3f, %.3f, %.3f)", v->x, v->y, v->z );
			lua_pushstring( L, buf );
			return 1;
		}

		int vec_clone( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			push_vec3( L, v->x, v->y, v->z );
			return 1;
		}

		int vec_init( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			v->x = luaL_optnumber( L, 2, 0.0 );
			v->y = luaL_optnumber( L, 3, 0.0 );
			v->z = luaL_optnumber( L, 4, 0.0 );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int vec_unpack( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			lua_pushnumber( L, v->x );
			lua_pushnumber( L, v->y );
			lua_pushnumber( L, v->z );
			return 3;
		}

		int vec_length( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			lua_pushnumber( L, std::sqrt( v->x * v->x + v->y * v->y + v->z * v->z ) );
			return 1;
		}

		int vec_length2d( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			lua_pushnumber( L, std::sqrt( v->x * v->x + v->y * v->y ) );
			return 1;
		}

		int vec_lengthsqr( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			lua_pushnumber( L, v->x * v->x + v->y * v->y + v->z * v->z );
			return 1;
		}

		int vec_length2dsqr( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			lua_pushnumber( L, v->x * v->x + v->y * v->y );
			return 1;
		}

		int vec_dist( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double dx = a->x - b->x, dy = a->y - b->y, dz = a->z - b->z;
			lua_pushnumber( L, std::sqrt( dx * dx + dy * dy + dz * dz ) );
			return 1;
		}

		int vec_dist2d( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double dx = a->x - b->x, dy = a->y - b->y;
			lua_pushnumber( L, std::sqrt( dx * dx + dy * dy ) );
			return 1;
		}

		int vec_distsqr( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double dx = a->x - b->x, dy = a->y - b->y, dz = a->z - b->z;
			lua_pushnumber( L, dx * dx + dy * dy + dz * dz );
			return 1;
		}

		int vec_dist2dsqr( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double dx = a->x - b->x, dy = a->y - b->y;
			lua_pushnumber( L, dx * dx + dy * dy );
			return 1;
		}

		int vec_dot( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			lua_pushnumber( L, a->x * b->x + a->y * b->y + a->z * b->z );
			return 1;
		}

		int vec_cross( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			push_vec3( L, a->y * b->z - a->z * b->y, a->z * b->x - a->x * b->z, a->x * b->y - a->y * b->x );
			return 1;
		}

		int vec_normalize( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			const double len = std::sqrt( v->x * v->x + v->y * v->y + v->z * v->z );
			if ( len > 1e-12 )
			{
				v->x /= len;
				v->y /= len;
				v->z /= len;
			}
			lua_pushnumber( L, len );
			return 1;
		}

		int vec_normalized( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			const double len = std::sqrt( v->x * v->x + v->y * v->y + v->z * v->z );
			if ( len > 1e-12 )
				push_vec3( L, v->x / len, v->y / len, v->z / len );
			else
				push_vec3( L, 0.0, 0.0, 0.0 );
			return 1;
		}

		int vec_scale( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			const double s = luaL_checknumber( L, 2 );
			v->x *= s;
			v->y *= s;
			v->z *= s;
			lua_pushvalue( L, 1 );
			return 1;
		}

		int vec_scaled( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			const double s = luaL_checknumber( L, 2 );
			push_vec3( L, v->x * s, v->y * s, v->z * s );
			return 1;
		}

		int vec_lerp( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double t = luaL_checknumber( L, 3 );
			push_vec3( L, a->x + ( b->x - a->x ) * t, a->y + ( b->y - a->y ) * t, a->z + ( b->z - a->z ) * t );
			return 1;
		}

		int vec_to( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double dx = b->x - a->x, dy = b->y - a->y, dz = b->z - a->z;
			const double len = std::sqrt( dx * dx + dy * dy + dz * dz );
			if ( len > 1e-12 )
				push_vec3( L, dx / len, dy / len, dz / len );
			else
				push_vec3( L, 0.0, 0.0, 0.0 );
			return 1;
		}

		int vec_floor( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			v->x = std::floor( v->x );
			v->y = std::floor( v->y );
			v->z = std::floor( v->z );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int vec_ceil( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			v->x = std::ceil( v->x );
			v->y = std::ceil( v->y );
			v->z = std::ceil( v->z );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int vec_in_range( lua_State* L )
		{
			const auto* a = check_vec3( L, 1 );
			const auto* b = check_vec3( L, 2 );
			const double r = luaL_checknumber( L, 3 );
			const double dx = a->x - b->x, dy = a->y - b->y, dz = a->z - b->z;
			lua_pushboolean( L, ( dx * dx + dy * dy + dz * dz ) <= r * r ? 1 : 0 );
			return 1;
		}

		int vec_closest_ray_point( lua_State* L )
		{
			const auto* p = check_vec3( L, 1 );
			const auto* s = check_vec3( L, 2 );
			const auto* e = check_vec3( L, 3 );
			const double dx = e->x - s->x, dy = e->y - s->y, dz = e->z - s->z;
			const double len2 = dx * dx + dy * dy + dz * dz;
			if ( len2 <= 1e-12 )
			{
				push_vec3( L, s->x, s->y, s->z );
				return 1;
			}
			const double t = std::clamp( ( ( p->x - s->x ) * dx + ( p->y - s->y ) * dy + ( p->z - s->z ) * dz ) / len2, 0.0, 1.0 );
			push_vec3( L, s->x + dx * t, s->y + dy * t, s->z + dz * t );
			return 1;
		}

		int vec_dist_to_ray( lua_State* L )
		{
			const auto* p = check_vec3( L, 1 );
			const auto* s = check_vec3( L, 2 );
			const auto* dir = check_vec3( L, 3 );
			const double len2 = dir->x * dir->x + dir->y * dir->y + dir->z * dir->z;
			if ( len2 <= 1e-12 )
			{
				const double dx = p->x - s->x, dy = p->y - s->y, dz = p->z - s->z;
				lua_pushnumber( L, std::sqrt( dx * dx + dy * dy + dz * dz ) );
				return 1;
			}
			const double t = ( ( p->x - s->x ) * dir->x + ( p->y - s->y ) * dir->y + ( p->z - s->z ) * dir->z ) / len2;
			if ( t < 0.0 )
			{
				const double dx = p->x - s->x, dy = p->y - s->y, dz = p->z - s->z;
				lua_pushnumber( L, std::sqrt( dx * dx + dy * dy + dz * dz ) );
				return 1;
			}
			const double cx = s->x + dir->x * t - p->x;
			const double cy = s->y + dir->y * t - p->y;
			const double cz = s->z + dir->z * t - p->z;
			lua_pushnumber( L, std::sqrt( cx * cx + cy * cy + cz * cz ) );
			return 1;
		}

		int vec_angles( lua_State* L )
		{
			auto* v = check_vec3( L, 1 );
			const int argc = lua_gettop( L );
			if ( argc == 1 )
			{
				// Direction -> Euler angles (pitch, yaw, 0)
				const double len2d = std::sqrt( v->x * v->x + v->y * v->y );
				double pitch = 0.0;
				double yaw = 0.0;
				if ( len2d > 1e-9 || std::abs( v->z ) > 1e-9 )
				{
					pitch = std::atan2( -v->z, len2d ) * k_rad2deg;
					yaw = std::atan2( v->y, v->x ) * k_rad2deg;
				}
				push_vec3( L, pitch, yaw, 0.0 );
				return 1;
			}
			double pitch = 0.0, yaw = 0.0;
			if ( auto* ang = opt_vec3( L, 2 ) )
			{
				pitch = ang->x;
				yaw = ang->y;
			}
			else
			{
				pitch = luaL_checknumber( L, 2 );
				yaw = luaL_optnumber( L, 3, 0.0 );
			}
			const double sp = std::sin( pitch * k_deg2rad );
			const double cp = std::cos( pitch * k_deg2rad );
			const double sy = std::sin( yaw * k_deg2rad );
			const double cy = std::cos( yaw * k_deg2rad );
			v->x = cp * cy;
			v->y = cp * sy;
			v->z = -sp;
			lua_pushvalue( L, 1 );
			return 1;
		}

		int vec_vectors( lua_State* L )
		{
			const auto* f = check_vec3( L, 1 );
			const double flen = std::sqrt( f->x * f->x + f->y * f->y + f->z * f->z );
			lua_vec3 fwd = flen > 1e-9 ? lua_vec3{ f->x / flen, f->y / flen, f->z / flen } : lua_vec3{ 1.0, 0.0, 0.0 };
			lua_vec3 world_up = std::abs( fwd.z ) < 0.999 ? lua_vec3{ 0.0, 0.0, 1.0 } : lua_vec3{ 1.0, 0.0, 0.0 };
			// right = normalize(cross(fwd, world_up))
			double rx = fwd.y * world_up.z - fwd.z * world_up.y;
			double ry = fwd.z * world_up.x - fwd.x * world_up.z;
			double rz = fwd.x * world_up.y - fwd.y * world_up.x;
			const double rlen = std::sqrt( rx * rx + ry * ry + rz * rz );
			if ( rlen > 1e-9 ) { rx /= rlen; ry /= rlen; rz /= rlen; }
			// up = cross(right, fwd)
			const double ux = ry * fwd.z - rz * fwd.y;
			const double uy = rz * fwd.x - rx * fwd.z;
			const double uz = rx * fwd.y - ry * fwd.x;
			push_vec3( L, rx, ry, rz );
			push_vec3( L, ux, uy, uz );
			return 2;
		}

		int vec_to_screen( lua_State* L )
		{
			const auto* v = check_vec3( L, 1 );
			const auto res = project_world_to_screen( *v );
			if ( !res )
			{
				lua_pushnil( L );
				return 1;
			}
			push_vec3( L, res->x, res->y, 0.0 );
			return 1;
		}

		int vec_ctor( lua_State* L )
		{
			// Handles both vector(x, y, z) and vector:new(...)
			const int base = ( lua_istable( L, 1 ) ) ? 2 : 1;
			const double x = luaL_optnumber( L, base, 0.0 );
			const double y = luaL_optnumber( L, base + 1, 0.0 );
			const double z = luaL_optnumber( L, base + 2, 0.0 );
			push_vec3( L, x, y, z );
			return 1;
		}

		// --- Color helpers & methods ---
		void init_color_from_args( lua_State* L, int start, lua_color& c )
		{
			const int n = lua_gettop( L ) - start + 1;
			if ( n <= 0 )
			{
				c = { 255, 255, 255, 255 };
				return;
			}
			if ( lua_type( L, start ) == LUA_TSTRING )
			{
				std::size_t len = 0;
				const char* s = lua_tolstring( L, start, &len );
				if ( !parse_hex_color( std::string_view( s, len ), c ) )
					c = { 255, 255, 255, 255 };
				return;
			}
			if ( auto* other = opt_color( L, start ) )
			{
				c = *other;
				return;
			}
			if ( n == 1 )
			{
				const int g = clamp_u8_int( luaL_checknumber( L, start ) );
				c = { g, g, g, 255 };
			}
			else if ( n == 2 )
			{
				const int g = clamp_u8_int( luaL_checknumber( L, start ) );
				const int a = clamp_u8_int( luaL_checknumber( L, start + 1 ) );
				c = { g, g, g, a };
			}
			else if ( n == 3 )
			{
				c = {
					clamp_u8_int( luaL_checknumber( L, start ) ),
					clamp_u8_int( luaL_checknumber( L, start + 1 ) ),
					clamp_u8_int( luaL_checknumber( L, start + 2 ) ),
					255
				};
			}
			else
			{
				c = {
					clamp_u8_int( luaL_checknumber( L, start ) ),
					clamp_u8_int( luaL_checknumber( L, start + 1 ) ),
					clamp_u8_int( luaL_checknumber( L, start + 2 ) ),
					clamp_u8_int( luaL_checknumber( L, start + 3 ) )
				};
			}
		}

		int col_index( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			const char* key = luaL_checkstring( L, 2 );
			if ( key[ 0 ] != '\0' && key[ 1 ] == '\0' )
			{
				if ( key[ 0 ] == 'r' ) { lua_pushinteger( L, c->r ); return 1; }
				if ( key[ 0 ] == 'g' ) { lua_pushinteger( L, c->g ); return 1; }
				if ( key[ 0 ] == 'b' ) { lua_pushinteger( L, c->b ); return 1; }
				if ( key[ 0 ] == 'a' ) { lua_pushinteger( L, c->a ); return 1; }
			}
			luaL_getmetatable( L, k_col_mt );
			lua_getfield( L, -1, "__methods" );
			lua_pushvalue( L, 2 );
			lua_rawget( L, -2 );
			return 1;
		}

		int col_newindex( lua_State* L )
		{
			auto* c = check_color( L, 1 );
			const char* key = luaL_checkstring( L, 2 );
			const int val = clamp_u8_int( luaL_checknumber( L, 3 ) );
			if ( key[ 0 ] != '\0' && key[ 1 ] == '\0' )
			{
				if ( key[ 0 ] == 'r' ) { c->r = val; return 0; }
				if ( key[ 0 ] == 'g' ) { c->g = val; return 0; }
				if ( key[ 0 ] == 'b' ) { c->b = val; return 0; }
				if ( key[ 0 ] == 'a' ) { c->a = val; return 0; }
			}
			return luaL_error( L, "color has no writable field '%s'", key );
		}

		int col_eq( lua_State* L )
		{
			const auto* a = opt_color( L, 1 );
			const auto* b = opt_color( L, 2 );
			lua_pushboolean( L, ( a && b && a->r == b->r && a->g == b->g && a->b == b->b && a->a == b->a ) ? 1 : 0 );
			return 1;
		}

		int col_tostring( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			char buf[ 64 ];
			std::snprintf( buf, sizeof( buf ), "color(%d, %d, %d, %d)", c->r, c->g, c->b, c->a );
			lua_pushstring( L, buf );
			return 1;
		}

		int col_clone( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			push_color( L, c->r, c->g, c->b, c->a );
			return 1;
		}

		int col_init( lua_State* L )
		{
			auto* c = check_color( L, 1 );
			init_color_from_args( L, 2, *c );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int col_unpack( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			lua_pushinteger( L, c->r );
			lua_pushinteger( L, c->g );
			lua_pushinteger( L, c->b );
			lua_pushinteger( L, c->a );
			return 4;
		}

		int col_as_fraction( lua_State* L )
		{
			auto* c = check_color( L, 1 );
			c->r = clamp_u8_int( luaL_optnumber( L, 2, 1.0 ) * 255.0 );
			c->g = clamp_u8_int( luaL_optnumber( L, 3, 1.0 ) * 255.0 );
			c->b = clamp_u8_int( luaL_optnumber( L, 4, 1.0 ) * 255.0 );
			c->a = clamp_u8_int( luaL_optnumber( L, 5, 1.0 ) * 255.0 );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int col_to_fraction( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			lua_pushnumber( L, c->r / 255.0 );
			lua_pushnumber( L, c->g / 255.0 );
			lua_pushnumber( L, c->b / 255.0 );
			lua_pushnumber( L, c->a / 255.0 );
			return 4;
		}

		int col_as_int32( lua_State* L )
		{
			auto* c = check_color( L, 1 );
			const auto raw = luaL_checknumber( L, 2 );
			if ( !std::isfinite( raw ) || raw < -2147483648.0 || raw > 4294967295.0 )
				return luaL_error( L, "expected a packed 32-bit color" );
			const auto v = static_cast<std::uint32_t>( static_cast<std::int64_t>( raw ) );
			c->r = static_cast<int>( ( v >> 0 ) & 0xFFu );
			c->g = static_cast<int>( ( v >> 8 ) & 0xFFu );
			c->b = static_cast<int>( ( v >> 16 ) & 0xFFu );
			c->a = static_cast<int>( ( v >> 24 ) & 0xFFu );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int col_to_int32( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			const std::uint32_t v =
				( static_cast<std::uint32_t>( c->r & 0xFF ) << 0 ) |
				( static_cast<std::uint32_t>( c->g & 0xFF ) << 8 ) |
				( static_cast<std::uint32_t>( c->b & 0xFF ) << 16 ) |
				( static_cast<std::uint32_t>( c->a & 0xFF ) << 24 );
			lua_pushnumber( L, static_cast<double>( v ) );
			return 1;
		}

		int col_to_hex( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			char buf[ 16 ];
			std::snprintf( buf, sizeof( buf ), "%02X%02X%02X%02X", c->r & 0xFF, c->g & 0xFF, c->b & 0xFF, c->a & 0xFF );
			lua_pushstring( L, buf );
			return 1;
		}

		int col_as_hsv( lua_State* L )
		{
			auto* c = check_color( L, 1 );
			double h = std::fmod( luaL_checknumber( L, 2 ), 1.0 );
			if ( h < 0.0 ) h += 1.0;
			const double s = std::clamp( luaL_checknumber( L, 3 ), 0.0, 1.0 );
			const double v = std::clamp( luaL_checknumber( L, 4 ), 0.0, 1.0 );
			const double a = std::clamp( luaL_optnumber( L, 5, 1.0 ), 0.0, 1.0 );
			if ( !std::isfinite( h ) ) return luaL_error( L, "hue must be finite" );
			const double h6 = h * 6.0;
			const int i = static_cast<int>( std::floor( h6 ) ) % 6;
			const double f = h6 - std::floor( h6 );
			const double p = v * ( 1.0 - s );
			const double q = v * ( 1.0 - f * s );
			const double t = v * ( 1.0 - ( 1.0 - f ) * s );
			double r = v, g = t, b = p;
			switch ( i )
			{
			case 0: r = v; g = t; b = p; break;
			case 1: r = q; g = v; b = p; break;
			case 2: r = p; g = v; b = t; break;
			case 3: r = p; g = q; b = v; break;
			case 4: r = t; g = p; b = v; break;
			default: r = v; g = p; b = q; break;
			}
			c->r = clamp_u8_int( r * 255.0 );
			c->g = clamp_u8_int( g * 255.0 );
			c->b = clamp_u8_int( b * 255.0 );
			c->a = clamp_u8_int( a * 255.0 );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int col_to_hsv( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			const double r = c->r / 255.0, g = c->g / 255.0, b = c->b / 255.0;
			const double mx = std::max( { r, g, b } );
			const double mn = std::min( { r, g, b } );
			const double d = mx - mn;
			double h = 0.0;
			if ( d > 1e-9 )
			{
				if ( mx == r ) h = std::fmod( ( g - b ) / d + ( g < b ? 6.0 : 0.0 ), 6.0 ) / 6.0;
				else if ( mx == g ) h = ( ( b - r ) / d + 2.0 ) / 6.0;
				else h = ( ( r - g ) / d + 4.0 ) / 6.0;
			}
			const double s = mx > 1e-9 ? d / mx : 0.0;
			lua_pushnumber( L, h );
			lua_pushnumber( L, s );
			lua_pushnumber( L, mx );
			return 3;
		}

		double hue_to_rgb( double p, double q, double t )
		{
			if ( t < 0.0 ) t += 1.0;
			if ( t > 1.0 ) t -= 1.0;
			if ( t < 1.0 / 6.0 ) return p + ( q - p ) * 6.0 * t;
			if ( t < 0.5 ) return q;
			if ( t < 2.0 / 3.0 ) return p + ( q - p ) * ( 2.0 / 3.0 - t ) * 6.0;
			return p;
		}

		int col_as_hsl( lua_State* L )
		{
			auto* c = check_color( L, 1 );
			double h = std::fmod( luaL_checknumber( L, 2 ), 1.0 );
			if ( h < 0.0 ) h += 1.0;
			const double s = std::clamp( luaL_checknumber( L, 3 ), 0.0, 1.0 );
			const double l = std::clamp( luaL_checknumber( L, 4 ), 0.0, 1.0 );
			const double a = std::clamp( luaL_optnumber( L, 5, 1.0 ), 0.0, 1.0 );
			double r = l, g = l, b = l;
			if ( s > 1e-9 )
			{
				const double q = l < 0.5 ? l * ( 1.0 + s ) : l + s - l * s;
				const double p = 2.0 * l - q;
				r = hue_to_rgb( p, q, h + 1.0 / 3.0 );
				g = hue_to_rgb( p, q, h );
				b = hue_to_rgb( p, q, h - 1.0 / 3.0 );
			}
			c->r = clamp_u8_int( r * 255.0 );
			c->g = clamp_u8_int( g * 255.0 );
			c->b = clamp_u8_int( b * 255.0 );
			c->a = clamp_u8_int( a * 255.0 );
			lua_pushvalue( L, 1 );
			return 1;
		}

		int col_to_hsl( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			const double r = c->r / 255.0, g = c->g / 255.0, b = c->b / 255.0;
			const double mx = std::max( { r, g, b } );
			const double mn = std::min( { r, g, b } );
			const double l = ( mx + mn ) * 0.5;
			double h = 0.0, s = 0.0;
			const double d = mx - mn;
			if ( d > 1e-9 )
			{
				s = l > 0.5 ? d / ( 2.0 - mx - mn ) : d / ( mx + mn );
				if ( mx == r ) h = ( ( g - b ) / d + ( g < b ? 6.0 : 0.0 ) ) / 6.0;
				else if ( mx == g ) h = ( ( b - r ) / d + 2.0 ) / 6.0;
				else h = ( ( r - g ) / d + 4.0 ) / 6.0;
			}
			lua_pushnumber( L, h );
			lua_pushnumber( L, s );
			lua_pushnumber( L, l );
			return 3;
		}

		int col_lerp( lua_State* L )
		{
			const auto* a = check_color( L, 1 );
			const auto* b = check_color( L, 2 );
			const double t = std::clamp( luaL_checknumber( L, 3 ), 0.0, 1.0 );
			push_color( L,
				clamp_u8_int( a->r + ( b->r - a->r ) * t ),
				clamp_u8_int( a->g + ( b->g - a->g ) * t ),
				clamp_u8_int( a->b + ( b->b - a->b ) * t ),
				clamp_u8_int( a->a + ( b->a - a->a ) * t ) );
			return 1;
		}

		int col_grayscale( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			const double w = std::clamp( luaL_optnumber( L, 2, 1.0 ), 0.0, 1.0 );
			const double lum = 0.299 * c->r + 0.587 * c->g + 0.114 * c->b;
			push_color( L,
				clamp_u8_int( c->r + ( lum - c->r ) * w ),
				clamp_u8_int( c->g + ( lum - c->g ) * w ),
				clamp_u8_int( c->b + ( lum - c->b ) * w ),
				c->a );
			return 1;
		}

		int col_alpha_modulate( lua_State* L )
		{
			const auto* c = check_color( L, 1 );
			const int a = clamp_u8_int( luaL_checknumber( L, 2 ) );
			push_color( L, c->r, c->g, c->b, a );
			return 1;
		}

		int col_ctor( lua_State* L )
		{
			const int base = ( lua_istable( L, 1 ) ) ? 2 : 1;
			lua_color c{};
			init_color_from_args( L, base, c );
			push_color( L, c.r, c.g, c.b, c.a );
			return 1;
		}

		// --- math extensions ---
		int l_math_clamp( lua_State* L )
		{
			double v = luaL_checknumber( L, 1 );
			if ( !lua_isnoneornil( L, 2 ) )
			{
				const double mn = luaL_checknumber( L, 2 );
				if ( v < mn ) v = mn;
			}
			if ( !lua_isnoneornil( L, 3 ) )
			{
				const double mx = luaL_checknumber( L, 3 );
				if ( v > mx ) v = mx;
			}
			lua_pushnumber( L, v );
			return 1;
		}

		int l_math_map( lua_State* L )
		{
			double v = luaL_checknumber( L, 1 );
			const double in_from = luaL_checknumber( L, 2 );
			const double in_to = luaL_checknumber( L, 3 );
			const double out_from = luaL_checknumber( L, 4 );
			const double out_to = luaL_checknumber( L, 5 );
			const bool should_clamp = lua_toboolean( L, 6 ) != 0;
			if ( should_clamp )
			{
				const double lo = std::min( in_from, in_to );
				const double hi = std::max( in_from, in_to );
				v = std::clamp( v, lo, hi );
			}
			const double denom = in_to - in_from;
			const double t = std::abs( denom ) > 1e-12 ? ( v - in_from ) / denom : 0.0;
			lua_pushnumber( L, out_from + ( out_to - out_from ) * t );
			return 1;
		}

		int l_math_normalize_yaw( lua_State* L )
		{
			double x = luaL_checknumber( L, 1 );
			if ( !std::isfinite( x ) )
			{
				lua_pushnumber( L, 0.0 );
				return 1;
			}
			x = std::remainder( x, 360.0 );
			lua_pushnumber( L, x );
			return 1;
		}

		int l_math_difference( lua_State* L )
		{
			const double a = luaL_checknumber( L, 1 );
			const double b = luaL_checknumber( L, 2 );
			lua_pushnumber( L, std::abs( a - b ) );
			return 1;
		}
	} // namespace

	bool parse_hex_color( std::string_view hex, lua_color& out )
	{
		if ( !hex.empty( ) && hex.front( ) == '#' ) hex.remove_prefix( 1 );
		if ( hex.size( ) == 2 )
		{
			int g = 255;
			if ( !hex_byte( hex, 0, g ) ) return false;
			out = { g, g, g, 255 };
			return true;
		}
		if ( hex.size( ) == 4 )
		{
			int g = 255, a = 255;
			if ( !hex_byte( hex, 0, g ) || !hex_byte( hex, 2, a ) ) return false;
			out = { g, g, g, a };
			return true;
		}
		if ( hex.size( ) == 6 || hex.size( ) == 8 )
		{
			int r = 255, g = 255, b = 255, a = 255;
			if ( !hex_byte( hex, 0, r ) || !hex_byte( hex, 2, g ) || !hex_byte( hex, 4, b ) ) return false;
			if ( hex.size( ) == 8 && !hex_byte( hex, 6, a ) ) return false;
			out = { r, g, b, a };
			return true;
		}
		return false;
	}

	lua_vec3* push_vec3( lua_State* L, double x, double y, double z )
	{
		auto* v = static_cast<lua_vec3*>( lua_newuserdata( L, sizeof( lua_vec3 ) ) );
		v->x = x;
		v->y = y;
		v->z = z;
		luaL_getmetatable( L, k_vec_mt );
		lua_setmetatable( L, -2 );
		return v;
	}

	lua_vec3* check_vec3( lua_State* L, int idx )
	{
		return static_cast<lua_vec3*>( luaL_checkudata( L, idx, k_vec_mt ) );
	}

	lua_vec3* opt_vec3( lua_State* L, int idx )
	{
		if ( lua_type( L, idx ) != LUA_TUSERDATA ) return nullptr;
		if ( !lua_getmetatable( L, idx ) ) return nullptr;
		luaL_getmetatable( L, k_vec_mt );
		const bool match = lua_rawequal( L, -1, -2 ) != 0;
		lua_pop( L, 2 );
		return match ? static_cast<lua_vec3*>( lua_touserdata( L, idx ) ) : nullptr;
	}

	lua_color* push_color( lua_State* L, int r, int g, int b, int a )
	{
		auto* c = static_cast<lua_color*>( lua_newuserdata( L, sizeof( lua_color ) ) );
		c->r = std::clamp( r, 0, 255 );
		c->g = std::clamp( g, 0, 255 );
		c->b = std::clamp( b, 0, 255 );
		c->a = std::clamp( a, 0, 255 );
		luaL_getmetatable( L, k_col_mt );
		lua_setmetatable( L, -2 );
		return c;
	}

	lua_color* check_color( lua_State* L, int idx )
	{
		return static_cast<lua_color*>( luaL_checkudata( L, idx, k_col_mt ) );
	}

	lua_color* opt_color( lua_State* L, int idx )
	{
		if ( lua_type( L, idx ) != LUA_TUSERDATA ) return nullptr;
		if ( !lua_getmetatable( L, idx ) ) return nullptr;
		luaL_getmetatable( L, k_col_mt );
		const bool match = lua_rawequal( L, -1, -2 ) != 0;
		lua_pop( L, 2 );
		return match ? static_cast<lua_color*>( lua_touserdata( L, idx ) ) : nullptr;
	}

	void register_types_and_math( lua_State* L )
	{
		// Vector metatable
		static constexpr luaL_Reg vec_methods[]{
			{ "clone", vec_clone },
			{ "init", vec_init },
			{ "unpack", vec_unpack },
			{ "length", vec_length },
			{ "length2d", vec_length2d },
			{ "lengthsqr", vec_lengthsqr },
			{ "length2dsqr", vec_length2dsqr },
			{ "dist", vec_dist },
			{ "dist2d", vec_dist2d },
			{ "distsqr", vec_distsqr },
			{ "dist2dsqr", vec_dist2dsqr },
			{ "dot", vec_dot },
			{ "cross", vec_cross },
			{ "normalize", vec_normalize },
			{ "normalized", vec_normalized },
			{ "scale", vec_scale },
			{ "scaled", vec_scaled },
			{ "lerp", vec_lerp },
			{ "to", vec_to },
			{ "angles", vec_angles },
			{ "vectors", vec_vectors },
			{ "floor", vec_floor },
			{ "ceil", vec_ceil },
			{ "in_range", vec_in_range },
			{ "closest_ray_point", vec_closest_ray_point },
			{ "dist_to_ray", vec_dist_to_ray },
			{ "to_screen", vec_to_screen },
			{ nullptr, nullptr }
		};

		luaL_newmetatable( L, k_vec_mt );
		lua_pushcfunction( L, vec_index ); lua_setfield( L, -2, "__index" );
		lua_pushcfunction( L, vec_newindex ); lua_setfield( L, -2, "__newindex" );
		lua_pushcfunction( L, vec_add ); lua_setfield( L, -2, "__add" );
		lua_pushcfunction( L, vec_sub ); lua_setfield( L, -2, "__sub" );
		lua_pushcfunction( L, vec_mul ); lua_setfield( L, -2, "__mul" );
		lua_pushcfunction( L, vec_div ); lua_setfield( L, -2, "__div" );
		lua_pushcfunction( L, vec_unm ); lua_setfield( L, -2, "__unm" );
		lua_pushcfunction( L, vec_eq ); lua_setfield( L, -2, "__eq" );
		lua_pushcfunction( L, vec_tostring ); lua_setfield( L, -2, "__tostring" );
		lua_newtable( L );
		for ( const auto& m : vec_methods )
		{
			if ( !m.name ) break;
			lua_pushcfunction( L, m.func );
			lua_setfield( L, -2, m.name );
		}
		lua_setfield( L, -2, "__methods" );
		lua_pop( L, 1 );

		// Global callable `vector` table (plus Vector / Vector2D aliases for CS2 scripts)
		auto register_vec_global = [&]( const char* global_name ) {
			lua_newtable( L );
			lua_newtable( L );
			lua_pushcfunction( L, vec_ctor );
			lua_setfield( L, -2, "__call" );
			lua_setmetatable( L, -2 );
			lua_setglobal( L, global_name );
		};
		register_vec_global( "vector" );
		register_vec_global( "Vector" );
		register_vec_global( "Vector2D" );

		// Color metatable
		static constexpr luaL_Reg col_methods[]{
			{ "clone", col_clone },
			{ "init", col_init },
			{ "unpack", col_unpack },
			{ "as_fraction", col_as_fraction },
			{ "to_fraction", col_to_fraction },
			{ "as_int32", col_as_int32 },
			{ "to_int32", col_to_int32 },
			{ "to_hex", col_to_hex },
			{ "as_hsv", col_as_hsv },
			{ "to_hsv", col_to_hsv },
			{ "as_hsl", col_as_hsl },
			{ "to_hsl", col_to_hsl },
			{ "lerp", col_lerp },
			{ "grayscale", col_grayscale },
			{ "alpha_modulate", col_alpha_modulate },
			{ nullptr, nullptr }
		};

		luaL_newmetatable( L, k_col_mt );
		lua_pushcfunction( L, col_index ); lua_setfield( L, -2, "__index" );
		lua_pushcfunction( L, col_newindex ); lua_setfield( L, -2, "__newindex" );
		lua_pushcfunction( L, col_eq ); lua_setfield( L, -2, "__eq" );
		lua_pushcfunction( L, col_tostring ); lua_setfield( L, -2, "__tostring" );
		lua_newtable( L );
		for ( const auto& m : col_methods )
		{
			if ( !m.name ) break;
			lua_pushcfunction( L, m.func );
			lua_setfield( L, -2, m.name );
		}
		lua_setfield( L, -2, "__methods" );
		lua_pop( L, 1 );

		auto register_col_global = [&]( const char* global_name ) {
			lua_newtable( L );
			lua_newtable( L );
			lua_pushcfunction( L, col_ctor );
			lua_setfield( L, -2, "__call" );
			lua_setmetatable( L, -2 );
			lua_setglobal( L, global_name );
		};
		register_col_global( "color" );
		register_col_global( "Color" );

		// math extensions
		lua_getglobal( L, "math" );
		if ( lua_istable( L, -1 ) )
		{
			lua_pushcfunction( L, l_math_clamp ); lua_setfield( L, -2, "clamp" );
			lua_pushcfunction( L, l_math_map ); lua_setfield( L, -2, "map" );
			lua_pushcfunction( L, l_math_normalize_yaw ); lua_setfield( L, -2, "normalize_yaw" );
			lua_pushcfunction( L, l_math_difference ); lua_setfield( L, -2, "difference" );
		}
		lua_pop( L, 1 );
	}

} // namespace velocity::lua::detail
