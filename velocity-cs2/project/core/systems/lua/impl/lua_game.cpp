#include <core/systems/lua/lua_internal.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/rendering/rendering.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/materials.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/tracing.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>

namespace velocity::lua::detail {

	namespace {

		// --- Module name normalization (Windows Neverlose -> Linux CS2 .so) ---
		std::string normalize_module_name( std::string_view raw )
		{
			std::string name( raw );
			std::string lower = name;
			std::transform( lower.begin( ), lower.end( ), lower.begin( ),
							[]( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );

			if ( lower.ends_with( ".so" ) ) return name;
			if ( lower.ends_with( ".dll" ) )
			{
				const std::string stem = lower.substr( 0, lower.size( ) - 4 );
				if ( stem == "client" ) return "libclient.so";
				if ( stem == "engine2" || stem == "engine" ) return "libengine2.so";
				if ( stem == "tier0" ) return "libtier0.so";
				if ( stem == "materialsystem2" || stem == "materialsystem" ) return "libmaterialsystem2.so";
				if ( stem == "panorama" ) return "libpanorama.so";
				if ( stem == "rendersystemvulkan" || stem == "rendersystemdx11" ) return "librendersystemvulkan.so";
				if ( stem == "schemasystem" ) return "libschemasystem.so";
				if ( stem == "resourcesystem" ) return "libresourcesystem.so";
				if ( stem == "inputsystem" ) return "libinputsystem.so";
				if ( stem == "localize" ) return "liblocalize.so";
				if ( stem == "scenesystem" ) return "libscenesystem.so";
				if ( stem == "vphysics2" ) return "libvphysics2.so";
				if ( stem == "networksystem" ) return "libnetworksystem.so";
				if ( stem == "particles" ) return "libparticles.so";
				if ( stem == "soundsystem" ) return "libsoundsystem.so";
				if ( stem == "server" ) return "libserver.so";
				if ( stem == "animationsystem" ) return "libanimationsystem.so";
				if ( stem == "worldrenderer" ) return "libworldrenderer.so";
				return "lib" + stem + ".so";
			}
			if ( !lower.starts_with( "lib" ) ) return "lib" + name + ".so";
			return name + ".so";
		}

		// Normalize IDA patterns ("55 48 ?? 89 ?") to single-? tokens expected by memory::resolve_in_module
		std::string normalize_pattern( std::string_view raw )
		{
			std::string out;
			out.reserve( raw.size( ) );
			std::size_t i = 0;
			while ( i < raw.size( ) )
			{
				while ( i < raw.size( ) && std::isspace( static_cast<unsigned char>( raw[ i ] ) ) ) ++i;
				if ( i >= raw.size( ) ) break;
				std::size_t j = i;
				while ( j < raw.size( ) && !std::isspace( static_cast<unsigned char>( raw[ j ] ) ) ) ++j;
				const auto tok = raw.substr( i, j - i );
				if ( !out.empty( ) ) out.push_back( ' ' );
				if ( tok == "??" || tok == "?" )
					out.push_back( '?' );
				else
					out.append( tok );
				i = j;
			}
			return out;
		}

		// Read Linux Itanium ABI RTTI class name from an object's vtable pointer
		std::string read_rtti_classname( std::uintptr_t object )
		{
			if ( !object ) return {};
			const auto vt = memory::safe_read<std::uintptr_t>( object );
			if ( !vt || *vt < 0x10000 ) return {};
			const auto ti = memory::safe_read<std::uintptr_t>( *vt - sizeof( std::uintptr_t ) );
			if ( !ti || *ti < 0x10000 ) return {};
			const auto name_ptr = memory::safe_read<std::uintptr_t>( *ti + sizeof( std::uintptr_t ) );
			if ( !name_ptr || *name_ptr < 0x10000 ) return {};
			std::string mangled = memory::read_string( *name_ptr, 96 );
			if ( mangled.empty( ) ) return {};
			// Simple Itanium ABI demangle for top-level class names ("13C_CSPlayerPawn" -> "C_CSPlayerPawn")
			std::size_t pos = 0;
			while ( pos < mangled.size( ) && std::isdigit( static_cast<unsigned char>( mangled[ pos ] ) ) ) ++pos;
			if ( pos > 0 && pos < mangled.size( ) )
			{
				const std::size_t len = static_cast<std::size_t>( std::strtoull( mangled.c_str( ), nullptr, 10 ) );
				if ( len > 0 && pos + len <= mangled.size( ) )
					return mangled.substr( pos, len );
			}
			return mangled;
		}

		std::string read_designer_name( std::uintptr_t identity )
		{
			if ( !identity ) return {};
			static std::optional<std::uint32_t> cached_off;
			static bool looked_up = false;
			if ( !looked_up )
			{
				looked_up = true;
				cached_off = systems::schemas::try_lookup( "CEntityIdentity", fnv1a::runtime_hash( "m_designerName" ) );
			}
			if ( !cached_off ) return {};
			const auto str_ptr = memory::safe_read<std::uintptr_t>( identity + *cached_off );
			if ( !str_ptr || *str_ptr < 0x10000 ) return {};
			return memory::read_string( *str_ptr, 96 );
		}

		// --- Entity userdata ---
		struct entity_ud {
			std::uint32_t handle{ 0xffffffffu };
			std::uintptr_t object{ 0 };
			std::uintptr_t identity{ 0 };
			int index{ -1 };
		};

		int push_entity_ud( lua_State* L, std::uint32_t handle, std::uintptr_t object, std::uintptr_t identity, int index )
		{
			auto* mem = lua_newuserdata( L, sizeof( entity_ud ) );
			new ( mem ) entity_ud{ handle, object, identity, index };
			luaL_getmetatable( L, k_entity_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		entity_ud* check_entity( lua_State* L, int idx )
		{
			return static_cast<entity_ud*>( luaL_checkudata( L, idx, k_entity_mt ) );
		}

		entity_ud* opt_entity( lua_State* L, int idx )
		{
			void* p = lua_touserdata( L, idx );
			if ( !p || !lua_getmetatable( L, idx ) ) return nullptr;
			luaL_getmetatable( L, k_entity_mt );
			const bool eq = lua_rawequal( L, -1, -2 ) != 0;
			lua_pop( L, 2 );
			return eq ? static_cast<entity_ud*>( p ) : nullptr;
		}

		// Re-resolve current valid object address for this entity handle
		bool resolve_live_entity( const entity_ud& ud, std::uintptr_t& out_obj, std::uintptr_t& out_ident )
		{
			if ( ud.handle != 0xffffffffu )
			{
				if ( const auto view = velocity::game::runtime_entities( ) )
				{
					if ( const auto rec = view->by_handle( ud.handle ) )
					{
						out_obj = rec->object;
						out_ident = rec->identity;
						return out_obj != 0;
					}
					return false;
				}
			}
			out_obj = ud.object;
			out_ident = ud.identity;
			return out_obj != 0;
		}

		const velocity::game::player_frame* find_player_frame( const entity_ud& ud )
		{
			const auto& frames = velocity::game::player_frames( );
			for ( const auto& pf : frames )
			{
				if ( ud.handle != 0xffffffffu && ( pf.pawn == ud.handle || pf.controller == ud.handle ) )
					return &pf;
			}
			if ( ud.index > 0 )
			{
				for ( const auto& pf : frames )
				{
					if ( static_cast<int>( pf.pawn & 0x7fffu ) == ud.index ||
						 static_cast<int>( pf.controller & 0x7fffu ) == ud.index )
						return &pf;
				}
			}
			return nullptr;
		}

		std::optional<std::uint32_t> lookup_entity_schema( const std::string& classname, std::string_view prop )
		{
			const std::string prop_str( prop );
			const auto h = fnv1a::runtime_hash( prop_str.c_str( ) );
			if ( !classname.empty( ) )
			{
				if ( const auto off = systems::schemas::try_lookup( classname.c_str( ), h ) ) return off;
			}
			static constexpr const char* k_chain[]{
				"C_CSPlayerPawn",
				"C_CSPlayerPawnBase",
				"C_BasePlayerPawn",
				"C_BaseCombatCharacter",
				"C_BaseModelEntity",
				"C_BaseEntity",
				"CCSPlayerController",
				"CBasePlayerController",
				"C_CSWeaponBase",
				"C_BasePlayerWeapon",
				"C_EconEntity"
			};
			for ( const char* cls : k_chain )
			{
				if ( const auto off = systems::schemas::try_lookup( cls, h ) ) return off;
			}
			return std::nullopt;
		}

		// Entity methods
		int ent_is_valid( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			lua_pushboolean( L, resolve_live_entity( *ud, obj, ident ) ? 1 : 0 );
			return 1;
		}

		int ent_is_player( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( find_player_frame( *ud ) ) { lua_pushboolean( L, 1 ); return 1; }
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				const auto cls = read_rtti_classname( obj );
				lua_pushboolean( L, ( cls.find( "PlayerPawn" ) != std::string::npos ||
									  cls.find( "PlayerController" ) != std::string::npos ) ? 1 : 0 );
				return 1;
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int ent_is_weapon( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				const auto cls = read_rtti_classname( obj );
				const auto des = read_designer_name( ident );
				const bool w = cls.find( "Weapon" ) != std::string::npos || cls.find( "Knife" ) != std::string::npos ||
							   des.starts_with( "weapon_" );
				lua_pushboolean( L, w ? 1 : 0 );
				return 1;
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int ent_is_dormant( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			if ( !resolve_live_entity( *ud, obj, ident ) ) { lua_pushboolean( L, 1 ); return 1; }
			const auto scene_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_pGameSceneNode" ) );
			const auto dorm_off = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_bDormant" ) );
			if ( scene_off && dorm_off )
			{
				if ( const auto node = memory::safe_read<std::uintptr_t>( obj + *scene_off ); node && *node )
				{
					lua_pushboolean( L, memory::safe_read<bool>( *node + *dorm_off ).value_or( false ) ? 1 : 0 );
					return 1;
				}
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int ent_is_alive( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_pushboolean( L, pf->health > 0 ? 1 : 0 );
				return 1;
			}
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				const auto hp_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_iHealth" ) );
				const auto ls_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_lifeState" ) );
				if ( hp_off )
				{
					const int hp = memory::safe_read<int>( obj + *hp_off ).value_or( 0 );
					const std::uint8_t ls = ls_off ? memory::safe_read<std::uint8_t>( obj + *ls_off ).value_or( 0 ) : 0;
					lua_pushboolean( L, ( hp > 0 && ls == 0 ) ? 1 : 0 );
					return 1;
				}
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int ent_is_enemy( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			const auto lp = velocity::game::latest_local_player( );
			if ( !lp ) { lua_pushboolean( L, 0 ); return 1; }
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_pushboolean( L, ( pf->pawn != lp->pawn_handle && lp->other_team( pf->team ) ) ? 1 : 0 );
				return 1;
			}
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				if ( const auto team_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_iTeamNum" ) ) )
				{
					const int t = memory::safe_read<std::uint8_t>( obj + *team_off ).value_or( 0 );
					lua_pushboolean( L, ( ud->handle != lp->pawn_handle && lp->other_team( t ) ) ? 1 : 0 );
					return 1;
				}
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int ent_is_visible( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_pushboolean( L, pf->visible ? 1 : 0 );
				return 1;
			}
			lua_pushboolean( L, 0 );
			return 1;
		}

		int ent_get_index( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			lua_pushinteger( L, ud->index );
			return 1;
		}

		int ent_get_handle( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			lua_pushnumber( L, static_cast<double>( ud->handle ) );
			return 1;
		}

		int ent_get_name( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_pushlstring( L, pf->name.data( ), pf->name.size( ) );
				return 1;
			}
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				const auto des = read_designer_name( ident );
				if ( !des.empty( ) ) { lua_pushlstring( L, des.data( ), des.size( ) ); return 1; }
				const auto cls = read_rtti_classname( obj );
				lua_pushlstring( L, cls.data( ), cls.size( ) );
				return 1;
			}
			lua_pushstring( L, "" );
			return 1;
		}

		int ent_get_classname( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				auto cls = read_rtti_classname( obj );
				if ( cls.empty( ) ) cls = read_designer_name( ident );
				lua_pushlstring( L, cls.data( ), cls.size( ) );
				return 1;
			}
			lua_pushstring( L, "" );
			return 1;
		}

		int ent_get_origin( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				push_vec3( L, pf->origin.x, pf->origin.y, pf->origin.z );
				return 1;
			}
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				const auto scene_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_pGameSceneNode" ) );
				const auto orig_off = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_vecAbsOrigin" ) );
				if ( scene_off && orig_off )
				{
					if ( const auto node = memory::safe_read<std::uintptr_t>( obj + *scene_off ); node && *node )
					{
						if ( const auto v = memory::safe_read<math::vector3>( *node + *orig_off ) )
						{
							push_vec3( L, v->x, v->y, v->z );
							return 1;
						}
					}
				}
			}
			push_vec3( L, 0.0, 0.0, 0.0 );
			return 1;
		}

		int ent_get_angles( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				if ( const auto ang_off = systems::schemas::try_lookup( "C_CSPlayerPawn", fnv1a::runtime_hash( "m_angEyeAngles" ) ) )
				{
					if ( const auto v = memory::safe_read<math::vector3>( obj + *ang_off ) )
					{
						push_vec3( L, v->x, v->y, v->z );
						return 1;
					}
				}
			}
			push_vec3( L, 0.0, 0.0, 0.0 );
			return 1;
		}

		int ent_get_velocity( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				if ( const auto vel_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_vecAbsVelocity" ) ) )
				{
					if ( const auto v = memory::safe_read<math::vector3>( obj + *vel_off ) )
					{
						push_vec3( L, v->x, v->y, v->z );
						return 1;
					}
				}
			}
			push_vec3( L, 0.0, 0.0, 0.0 );
			return 1;
		}

		int ent_get_eye_position( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				// Bone 6 is head in CS2 skeleton; fallback to origin + 64
				const auto& head = pf->bones[ 6 ].position;
				if ( std::isfinite( head.x ) && head.length_sqr( ) > 1.0f )
				{
					push_vec3( L, head.x, head.y, head.z );
					return 1;
				}
				push_vec3( L, pf->origin.x, pf->origin.y, pf->origin.z + 64.0 );
				return 1;
			}
			std::uintptr_t obj = 0, ident = 0;
			if ( resolve_live_entity( *ud, obj, ident ) )
			{
				const auto scene_off = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_pGameSceneNode" ) );
				const auto orig_off = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_vecAbsOrigin" ) );
				const auto vo_off = systems::schemas::try_lookup( "C_BaseModelEntity", fnv1a::runtime_hash( "m_vecViewOffset" ) );
				if ( scene_off && orig_off )
				{
					if ( const auto node = memory::safe_read<std::uintptr_t>( obj + *scene_off ); node && *node )
					{
						const auto orig = memory::safe_read<math::vector3>( *node + *orig_off ).value_or( math::vector3{} );
						const auto vo = vo_off ? memory::safe_read<math::vector3>( obj + *vo_off ).value_or( math::vector3{ 0, 0, 64 } )
											   : math::vector3{ 0, 0, 64 };
						push_vec3( L, orig.x + vo.x, orig.y + vo.y, orig.z + vo.z );
						return 1;
					}
				}
			}
			push_vec3( L, 0.0, 0.0, 0.0 );
			return 1;
		}

		int ent_get_bbox( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				const auto b = velocity::game::project_bounds( *pf );
				lua_newtable( L );
				push_vec3( L, b.min.x, b.min.y, 0.0 ); lua_setfield( L, -2, "pos1" );
				push_vec3( L, b.max.x, b.max.y, 0.0 ); lua_setfield( L, -2, "pos2" );
				lua_pushnumber( L, b.valid ? 1.0 : 0.0 ); lua_setfield( L, -2, "alpha" );
				return 1;
			}
			lua_newtable( L );
			push_vec3( L, 0.0, 0.0, 0.0 ); lua_setfield( L, -2, "pos1" );
			push_vec3( L, 0.0, 0.0, 0.0 ); lua_setfield( L, -2, "pos2" );
			lua_pushnumber( L, 0.0 ); lua_setfield( L, -2, "alpha" );
			return 1;
		}

		int ent_get_bone_position( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			const int bone = static_cast<int>( luaL_checkinteger( L, 2 ) );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				if ( bone >= 0 && bone < static_cast<int>( pf->bones.size( ) ) )
				{
					const auto& p = pf->bones[ static_cast<std::size_t>( bone ) ].position;
					push_vec3( L, p.x, p.y, p.z );
					return 1;
				}
			}
			lua_pushnil( L );
			return 1;
		}

		int ent_get_hitbox_position( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			const int hb = static_cast<int>( luaL_checkinteger( L, 2 ) );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				// Map standard CS2 hitbox index (0=head, 1=neck, 2=pelvis, 3=stomach, 4=chest, ...) to bone snapshot
				static constexpr int k_hb_to_bone[]{ 6, 5, 0, 2, 3, 4, 4, 22, 25, 23, 26, 24, 27, 10, 15, 8, 13, 9, 14 };
				int bone = 6;
				if ( hb >= 0 && hb < static_cast<int>( std::size( k_hb_to_bone ) ) ) bone = k_hb_to_bone[ hb ];
				bone = std::clamp( bone, 0, static_cast<int>( pf->bones.size( ) ) - 1 );
				const auto& p = pf->bones[ static_cast<std::size_t>( bone ) ].position;
				push_vec3( L, p.x, p.y, p.z );
				return 1;
			}
			lua_pushnil( L );
			return 1;
		}

		int ent_get_player_weapon( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uint32_t wh = 0xffffffffu;
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				wh = pf->weapon.handle;
			}
			else
			{
				std::uintptr_t obj = 0, ident = 0;
				if ( resolve_live_entity( *ud, obj, ident ) )
				{
					const auto ws_off = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pWeaponServices" ) );
					const auto aw_off = systems::schemas::try_lookup( "CPlayer_WeaponServices", fnv1a::runtime_hash( "m_hActiveWeapon" ) );
					if ( ws_off && aw_off )
					{
						if ( const auto ws = memory::safe_read<std::uintptr_t>( obj + *ws_off ); ws && *ws )
							wh = memory::safe_read<std::uint32_t>( *ws + *aw_off ).value_or( 0xffffffffu );
					}
				}
			}
			if ( wh != 0xffffffffu && wh != 0 )
			{
				if ( const auto view = velocity::game::runtime_entities( ) )
				{
					if ( const auto rec = view->by_handle( wh ) )
					{
						return push_entity_ud( L, rec->handle, rec->object, rec->identity,
											   static_cast<int>( view->handle_index( rec->handle ) ) );
					}
				}
			}
			lua_pushnil( L );
			return 1;
		}

		int ent_get_weapon_name( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_pushlstring( L, pf->weapon.name.data( ), pf->weapon.name.size( ) );
				return 1;
			}
			return ent_get_name( L );
		}

		int ent_get_weapon_info( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_newtable( L );
				lua_pushlstring( L, pf->weapon.name.data( ), pf->weapon.name.size( ) ); lua_setfield( L, -2, "name" );
				lua_pushinteger( L, pf->weapon.ammo ); lua_setfield( L, -2, "ammo" );
				lua_pushinteger( L, pf->weapon.max_ammo ); lua_setfield( L, -2, "max_ammo" );
				return 1;
			}
			lua_pushnil( L );
			return 1;
		}

		int ent_get_player_info( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				lua_newtable( L );
				lua_pushlstring( L, pf->name.data( ), pf->name.size( ) ); lua_setfield( L, -2, "name" );
				lua_pushinteger( L, pf->team ); lua_setfield( L, -2, "team" );
				lua_pushinteger( L, pf->health ); lua_setfield( L, -2, "health" );
				lua_pushinteger( L, pf->armor ); lua_setfield( L, -2, "armor" );
				lua_pushinteger( L, pf->money ); lua_setfield( L, -2, "money" );
				lua_pushinteger( L, pf->ping ); lua_setfield( L, -2, "ping" );
				lua_pushboolean( L, pf->scoped ? 1 : 0 ); lua_setfield( L, -2, "scoped" );
				lua_pushboolean( L, pf->defusing ? 1 : 0 ); lua_setfield( L, -2, "defusing" );
				lua_pushboolean( L, pf->helmet ? 1 : 0 ); lua_setfield( L, -2, "helmet" );
				lua_pushboolean( L, pf->defuser ? 1 : 0 ); lua_setfield( L, -2, "defuser" );
				lua_pushboolean( L, pf->flashed ? 1 : 0 ); lua_setfield( L, -2, "flashed" );
				lua_pushboolean( L, pf->visible ? 1 : 0 ); lua_setfield( L, -2, "visible" );
				return 1;
			}
			lua_pushnil( L );
			return 1;
		}

		int ent_get_network_state( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			std::uintptr_t obj = 0, ident = 0;
			lua_pushinteger( L, resolve_live_entity( *ud, obj, ident ) ? 0 : 1 );
			return 1;
		}

		int ent_index( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );

			// ent[0] -> FFI void* pointer to live entity object (Neverlose convention)
			if ( lua_type( L, 2 ) == LUA_TNUMBER && lua_tointeger( L, 2 ) == 0 )
			{
				std::uintptr_t obj = 0, ident = 0;
				if ( resolve_live_entity( *ud, obj, ident ) )
					push_ffi_void_ptr( L, obj );
				else
					lua_pushnil( L );
				return 1;
			}

			if ( lua_type( L, 2 ) != LUA_TSTRING )
			{
				lua_pushnil( L );
				return 1;
			}

			// First check method table
			luaL_getmetatable( L, k_entity_mt );
			lua_getfield( L, -1, "__methods" );
			lua_pushvalue( L, 2 );
			lua_rawget( L, -2 );
			if ( !lua_isnil( L, -1 ) ) return 1;
			lua_pop( L, 3 );

			const std::string_view prop = lua_tostring( L, 2 );

			// Fast snapshot shortcuts for common player properties
			if ( const auto* pf = find_player_frame( *ud ) )
			{
				if ( prop == "m_iHealth" ) { lua_pushinteger( L, pf->health ); return 1; }
				if ( prop == "m_iTeamNum" ) { lua_pushinteger( L, pf->team ); return 1; }
				if ( prop == "m_ArmorValue" ) { lua_pushinteger( L, pf->armor ); return 1; }
				if ( prop == "m_bIsScoped" ) { lua_pushboolean( L, pf->scoped ? 1 : 0 ); return 1; }
				if ( prop == "m_bIsDefusing" ) { lua_pushboolean( L, pf->defusing ? 1 : 0 ); return 1; }
				if ( prop == "m_bHasHelmet" ) { lua_pushboolean( L, pf->helmet ? 1 : 0 ); return 1; }
				if ( prop == "m_bHasDefuser" ) { lua_pushboolean( L, pf->defuser ? 1 : 0 ); return 1; }
				if ( prop == "m_iPing" ) { lua_pushinteger( L, pf->ping ); return 1; }
				if ( prop == "m_iAccount" ) { lua_pushinteger( L, pf->money ); return 1; }
				if ( prop == "m_vecOrigin" || prop == "m_vecAbsOrigin" ) { push_vec3( L, pf->origin.x, pf->origin.y, pf->origin.z ); return 1; }
			}

			// Dynamic runtime schema property read
			std::uintptr_t obj = 0, ident = 0;
			if ( !resolve_live_entity( *ud, obj, ident ) ) { lua_pushnil( L ); return 1; }

			const auto cls = read_rtti_classname( obj );
			const auto off = lookup_entity_schema( cls, prop );
			if ( !off ) { lua_pushnil( L ); return 1; }
			const std::uintptr_t addr = obj + *off;

			if ( prop.starts_with( "m_b" ) || prop.starts_with( "b" ) )
			{
				lua_pushboolean( L, memory::safe_read<bool>( addr ).value_or( false ) ? 1 : 0 );
				return 1;
			}
			if ( prop.starts_with( "m_fl" ) || prop.starts_with( "m_f" ) )
			{
				lua_pushnumber( L, static_cast<double>( memory::safe_read<float>( addr ).value_or( 0.0f ) ) );
				return 1;
			}
			if ( prop.starts_with( "m_vec" ) || prop.starts_with( "m_ang" ) || prop.starts_with( "m_v" ) )
			{
				const auto v = memory::safe_read<math::vector3>( addr ).value_or( math::vector3{} );
				push_vec3( L, v.x, v.y, v.z );
				return 1;
			}
			if ( prop.starts_with( "m_h" ) )
			{
				const auto h = memory::safe_read<std::uint32_t>( addr ).value_or( 0xffffffffu );
				if ( h != 0xffffffffu && h != 0 )
				{
					if ( const auto view = velocity::game::runtime_entities( ) )
					{
						if ( const auto rec = view->by_handle( h ) )
							return push_entity_ud( L, rec->handle, rec->object, rec->identity,
												   static_cast<int>( view->handle_index( rec->handle ) ) );
					}
				}
				lua_pushnil( L );
				return 1;
			}
			if ( prop.starts_with( "m_sz" ) || prop.starts_with( "m_isz" ) )
			{
				const auto ptr = memory::safe_read<std::uintptr_t>( addr ).value_or( 0 );
				const auto s = ptr > 0x10000 ? memory::read_string( ptr, 128 ) : memory::read_string( addr, 128 );
				lua_pushlstring( L, s.data( ), s.size( ) );
				return 1;
			}
			if ( prop.starts_with( "m_p" ) )
			{
				const auto ptr = memory::safe_read<std::uintptr_t>( addr ).value_or( 0 );
				if ( ptr ) push_ffi_void_ptr( L, ptr );
				else lua_pushnil( L );
				return 1;
			}
			if ( prop.starts_with( "m_clr" ) )
			{
				const auto raw = memory::safe_read<std::uint32_t>( addr ).value_or( 0xffffffffu );
				push_color( L, static_cast<int>( raw & 0xffu ), static_cast<int>( ( raw >> 8 ) & 0xffu ),
							static_cast<int>( ( raw >> 16 ) & 0xffu ), static_cast<int>( ( raw >> 24 ) & 0xffu ) );
				return 1;
			}
			// Default: int32
			lua_pushinteger( L, memory::safe_read<std::int32_t>( addr ).value_or( 0 ) );
			return 1;
		}

		int ent_eq( lua_State* L )
		{
			const auto* a = opt_entity( L, 1 );
			const auto* b = opt_entity( L, 2 );
			lua_pushboolean( L, ( a && b && a->handle == b->handle && a->object == b->object ) ? 1 : 0 );
			return 1;
		}

		int ent_tostring( lua_State* L )
		{
			const auto* ud = check_entity( L, 1 );
			char buf[ 96 ]{};
			std::snprintf( buf, sizeof( buf ), "entity(idx=%d, handle=0x%x, ptr=0x%llx)",
						   ud->index, ud->handle, static_cast<unsigned long long>( ud->object ) );
			lua_pushstring( L, buf );
			return 1;
		}

		// --- entity.* globals ---
		int l_entity_get_local_player( lua_State* L )
		{
			const auto lp = velocity::game::latest_local_player( );
			if ( !lp || !lp->pawn_handle )
			{
				lua_pushnil( L );
				return 1;
			}
			if ( const auto view = velocity::game::runtime_entities( ) )
			{
				if ( const auto rec = view->by_handle( lp->pawn_handle ) )
				{
					return push_entity_ud( L, rec->handle, rec->object, rec->identity,
										   static_cast<int>( view->handle_index( rec->handle ) ) );
				}
			}
			return push_entity_ud( L, lp->pawn_handle, 0, 0, static_cast<int>( lp->pawn_handle & 0x7fffu ) );
		}

		int l_entity_get_players( lua_State* L )
		{
			const bool enemies_only = lua_toboolean( L, 1 ) != 0;
			const bool include_dormant = lua_toboolean( L, 2 ) != 0;
			const bool has_cb = lua_isfunction( L, 3 );
			( void )include_dormant;

			const auto lp = velocity::game::latest_local_player( );
			const auto view = velocity::game::runtime_entities( );
			const auto& frames = velocity::game::player_frames( );

			if ( !has_cb ) lua_newtable( L );
			int out_i = 1;
			for ( const auto& pf : frames )
			{
				if ( enemies_only && lp && ( pf.pawn == lp->pawn_handle || !lp->other_team( pf.team ) ) )
					continue;
				std::uintptr_t obj = 0, ident = 0;
				int idx = static_cast<int>( pf.pawn & 0x7fffu );
				if ( view )
				{
					if ( const auto rec = view->by_handle( pf.pawn ) )
					{
						obj = rec->object;
						ident = rec->identity;
						idx = static_cast<int>( view->handle_index( rec->handle ) );
					}
				}
				if ( has_cb )
				{
					lua_pushvalue( L, 3 );
					push_entity_ud( L, pf.pawn, obj, ident, idx );
					safe_pcall( L, 1, 0, "entity.get_players" );
				}
				else
				{
					push_entity_ud( L, pf.pawn, obj, ident, idx );
					lua_rawseti( L, -2, out_i++ );
				}
			}
			return has_cb ? 0 : 1;
		}

		int l_entity_get( lua_State* L )
		{
			const auto idx_num = static_cast<std::uint64_t>( luaL_checknumber( L, 1 ) );
			if ( const auto view = velocity::game::runtime_entities( ) )
			{
				std::optional<velocity::game::entity_record> rec;
				if ( idx_num <= 0x7fffu )
					rec = view->by_index( static_cast<int>( idx_num ) );
				else
					rec = view->by_handle( static_cast<std::uint32_t>( idx_num ) );
				if ( rec )
				{
					return push_entity_ud( L, rec->handle, rec->object, rec->identity,
										   static_cast<int>( view->handle_index( rec->handle ) ) );
				}
			}
			lua_pushnil( L );
			return 1;
		}

		int l_entity_get_entities( lua_State* L )
		{
			std::string filter;
			if ( lua_type( L, 1 ) == LUA_TSTRING ) filter = lua_tostring( L, 1 );
			const bool has_cb = lua_isfunction( L, 3 ) || ( lua_isfunction( L, 2 ) && lua_isnoneornil( L, 3 ) );
			const int cb_idx = lua_isfunction( L, 3 ) ? 3 : ( lua_isfunction( L, 2 ) ? 2 : 0 );

			const auto view = velocity::game::runtime_entities( );
			if ( !has_cb ) lua_newtable( L );
			if ( !view ) return has_cb ? 0 : 1;

			const auto recs = view->records( );
			int out_i = 1;
			for ( const auto& rec : recs )
			{
				if ( !filter.empty( ) )
				{
					const auto cls = read_rtti_classname( rec.object );
					const auto des = read_designer_name( rec.identity );
					if ( cls != filter && des != filter &&
						 cls.find( filter ) == std::string::npos && des.find( filter ) == std::string::npos )
						continue;
				}
				const int idx = static_cast<int>( view->handle_index( rec.handle ) );
				if ( has_cb )
				{
					lua_pushvalue( L, cb_idx );
					push_entity_ud( L, rec.handle, rec.object, rec.identity, idx );
					safe_pcall( L, 1, 0, "entity.get_entities" );
				}
				else
				{
					push_entity_ud( L, rec.handle, rec.object, rec.identity, idx );
					lua_rawseti( L, -2, out_i++ );
				}
			}
			return has_cb ? 0 : 1;
		}

		// --- Trace userdata (utils.trace_line / utils.trace_hull) ---
		struct trace_ud {
			lua_vec3 start_pos{};
			lua_vec3 end_pos{};
			lua_vec3 plane_normal{};
			double fraction{ 1.0 };
			bool hit{ false };
			bool all_solid{ false };
			std::uintptr_t hit_entity{ 0 };
		};

		int push_trace_ud( lua_State* L, const lua_vec3& start, const std::optional<velocity::game::trace_result>& tr )
		{
			auto* mem = lua_newuserdata( L, sizeof( trace_ud ) );
			auto* ud = new ( mem ) trace_ud{};
			ud->start_pos = start;
			if ( tr )
			{
				ud->end_pos = { tr->end.x, tr->end.y, tr->end.z };
				ud->plane_normal = { tr->normal.x, tr->normal.y, tr->normal.z };
				ud->fraction = static_cast<double>( tr->fraction );
				ud->hit = tr->hit || tr->fraction < 0.999f;
				ud->all_solid = tr->all_solid;
				ud->hit_entity = tr->hit_entity;
			}
			else
			{
				ud->end_pos = start;
				ud->fraction = 1.0;
			}
			luaL_getmetatable( L, k_trace_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		int trace_did_hit( lua_State* L )
		{
			const auto* ud = static_cast<trace_ud*>( luaL_checkudata( L, 1, k_trace_mt ) );
			lua_pushboolean( L, ( ud->hit || ud->fraction < 1.0 || ud->all_solid ) ? 1 : 0 );
			return 1;
		}

		int trace_did_hit_world( lua_State* L )
		{
			const auto* ud = static_cast<trace_ud*>( luaL_checkudata( L, 1, k_trace_mt ) );
			lua_pushboolean( L, ( ud->hit && ud->hit_entity == 0 ) ? 1 : 0 );
			return 1;
		}

		int trace_did_hit_non_world( lua_State* L )
		{
			const auto* ud = static_cast<trace_ud*>( luaL_checkudata( L, 1, k_trace_mt ) );
			lua_pushboolean( L, ( ud->hit && ud->hit_entity != 0 ) ? 1 : 0 );
			return 1;
		}

		int trace_is_visible( lua_State* L )
		{
			const auto* ud = static_cast<trace_ud*>( luaL_checkudata( L, 1, k_trace_mt ) );
			lua_pushboolean( L, ( !ud->all_solid && ud->fraction > 0.97 ) ? 1 : 0 );
			return 1;
		}

		int trace_index( lua_State* L )
		{
			const auto* ud = static_cast<trace_ud*>( luaL_checkudata( L, 1, k_trace_mt ) );
			const std::string_view k = luaL_checkstring( L, 2 );
			if ( k == "start_pos" ) { push_vec3( L, ud->start_pos.x, ud->start_pos.y, ud->start_pos.z ); return 1; }
			if ( k == "end_pos" ) { push_vec3( L, ud->end_pos.x, ud->end_pos.y, ud->end_pos.z ); return 1; }
			if ( k == "fraction" ) { lua_pushnumber( L, ud->fraction ); return 1; }
			if ( k == "all_solid" ) { lua_pushboolean( L, ud->all_solid ? 1 : 0 ); return 1; }
			if ( k == "start_solid" ) { lua_pushboolean( L, ud->all_solid ? 1 : 0 ); return 1; }
			if ( k == "hit" ) { lua_pushboolean( L, ud->hit ? 1 : 0 ); return 1; }
			if ( k == "plane" )
			{
				lua_newtable( L );
				push_vec3( L, ud->plane_normal.x, ud->plane_normal.y, ud->plane_normal.z );
				lua_setfield( L, -2, "normal" );
				return 1;
			}
			if ( k == "entity" )
			{
				if ( ud->hit_entity )
					return push_entity_ud( L, 0xffffffffu, ud->hit_entity, 0, -1 );
				lua_pushnil( L );
				return 1;
			}
			if ( k == "did_hit" ) { lua_pushcfunction( L, trace_did_hit ); return 1; }
			if ( k == "did_hit_world" ) { lua_pushcfunction( L, trace_did_hit_world ); return 1; }
			if ( k == "did_hit_non_world" ) { lua_pushcfunction( L, trace_did_hit_non_world ); return 1; }
			if ( k == "is_visible" ) { lua_pushcfunction( L, trace_is_visible ); return 1; }
			lua_pushnil( L );
			return 1;
		}

		std::uintptr_t resolve_skip_arg( lua_State* L, int idx )
		{
			if ( lua_isnoneornil( L, idx ) ) return 0;
			if ( const auto* e = opt_entity( L, idx ) )
			{
				std::uintptr_t obj = 0, ident = 0;
				return resolve_live_entity( *e, obj, ident ) ? obj : 0;
			}
			if ( lua_istable( L, idx ) )
			{
				lua_rawgeti( L, idx, 1 );
				const auto ptr = resolve_skip_arg( L, -1 );
				lua_pop( L, 1 );
				return ptr;
			}
			return lua_to_ptr( L, idx );
		}

		// --- Expanded utils.* (low-level RE + tracing + net_channel) ---
		int l_utils_opcode_scan( lua_State* L )
		{
			const char* mod_raw = luaL_checkstring( L, 1 );
			const char* sig_raw = luaL_checkstring( L, 2 );
			const std::ptrdiff_t off = static_cast<std::ptrdiff_t>( luaL_optnumber( L, 3, 0.0 ) );
			const auto mod_name = normalize_module_name( mod_raw );
			const auto mod = memory::find_module( mod_name );
			if ( !mod )
			{
				lua_pushnil( L );
				return 1;
			}
			const auto pat = normalize_pattern( sig_raw );
			const auto found = memory::resolve_in_module( *mod, pat );
			if ( !found )
			{
				lua_pushnil( L );
				return 1;
			}
			push_ffi_void_ptr( L, static_cast<std::uintptr_t>( static_cast<std::intptr_t>( found ) + off ) );
			return 1;
		}

		int l_utils_create_interface( lua_State* L )
		{
			const char* mod_raw = luaL_checkstring( L, 1 );
			const char* iface = luaL_checkstring( L, 2 );
			const auto mod_name = normalize_module_name( mod_raw );
			const auto ptr = memory::get_module_interface( mod_name + ":" + iface );
			if ( !ptr )
			{
				lua_pushnil( L );
				return 1;
			}
			push_ffi_void_ptr( L, ptr );
			return 1;
		}

		int l_utils_get_module_base( lua_State* L )
		{
			const char* mod_raw = luaL_checkstring( L, 1 );
			const auto base = memory::get_module_base( normalize_module_name( mod_raw ) );
			if ( !base ) { lua_pushnil( L ); return 1; }
			push_ffi_void_ptr( L, base );
			return 1;
		}

		int l_utils_get_export( lua_State* L )
		{
			const char* mod_raw = luaL_checkstring( L, 1 );
			const char* sym = luaL_checkstring( L, 2 );
			const auto addr = memory::get_module_export( normalize_module_name( mod_raw ) + ":" + sym );
			if ( !addr ) { lua_pushnil( L ); return 1; }
			push_ffi_void_ptr( L, addr );
			return 1;
		}

		int l_utils_get_vtable( lua_State* L )
		{
			const char* mod_raw = luaL_checkstring( L, 1 );
			const char* cls = luaL_checkstring( L, 2 );
			const auto base = memory::get_module_base( normalize_module_name( mod_raw ) );
			if ( !base ) { lua_pushnil( L ); return 1; }
			const auto vt = memory::find_vtable_by_rtti( base, cls );
			if ( !vt ) { lua_pushnil( L ); return 1; }
			push_ffi_void_ptr( L, vt );
			return 1;
		}

		int l_utils_get_netvar_offset( lua_State* L )
		{
			const char* cls = luaL_checkstring( L, 1 );
			const char* prop = luaL_checkstring( L, 2 );
			const auto off = systems::schemas::try_lookup( cls, fnv1a::runtime_hash( prop ) );
			if ( !off ) { lua_pushnil( L ); return 1; }
			lua_pushinteger( L, static_cast<lua_Integer>( *off ) );
			return 1;
		}

		int l_utils_trace_line( lua_State* L )
		{
			const auto* from = check_vec3( L, 1 );
			const auto* to = check_vec3( L, 2 );
			const auto skip = resolve_skip_arg( L, 3 );
			const auto mask = static_cast<std::uint64_t>( luaL_optnumber( L, 4, static_cast<double>( 0x1c3003 ) ) );
			const auto layer = static_cast<std::uint8_t>( luaL_optinteger( L, 5, 4 ) );
			const math::vector3 s{ static_cast<float>( from->x ), static_cast<float>( from->y ), static_cast<float>( from->z ) };
			const math::vector3 e{ static_cast<float>( to->x ), static_cast<float>( to->y ), static_cast<float>( to->z ) };
			const auto res = velocity::game::trace_line( s, e, skip, mask, layer );
			return push_trace_ud( L, *from, res );
		}

		int l_utils_trace_hull( lua_State* L )
		{
			const auto* from = check_vec3( L, 1 );
			const auto* to = check_vec3( L, 2 );
			const auto* mins = check_vec3( L, 3 );
			const auto* maxs = check_vec3( L, 4 );
			const auto skip = resolve_skip_arg( L, 5 );
			const auto mask = static_cast<std::uint64_t>( luaL_optnumber( L, 6, static_cast<double>( 0x1c3003 ) ) );
			const auto layer = static_cast<std::uint8_t>( luaL_optinteger( L, 7, 4 ) );
			const math::vector3 s{ static_cast<float>( from->x ), static_cast<float>( from->y ), static_cast<float>( from->z ) };
			const math::vector3 e{ static_cast<float>( to->x ), static_cast<float>( to->y ), static_cast<float>( to->z ) };
			const math::vector3 mn{ static_cast<float>( mins->x ), static_cast<float>( mins->y ), static_cast<float>( mins->z ) };
			const math::vector3 mx{ static_cast<float>( maxs->x ), static_cast<float>( maxs->y ), static_cast<float>( maxs->z ) };
			const auto res = velocity::game::trace_hull( s, e, mn, mx, skip, mask, layer );
			return push_trace_ud( L, *from, res );
		}

		int l_utils_net_channel( lua_State* L )
		{
			const auto lp = velocity::game::latest_local_player( );
			double ping_s = 0.0;
			if ( lp )
			{
				for ( const auto& pf : velocity::game::player_frames( ) )
				{
					if ( pf.pawn == lp->pawn_handle )
					{
						ping_s = static_cast<double>( pf.ping ) * 0.001;
						break;
					}
				}
			}
			lua_newtable( L );
			lua_pushnumber( L, ping_s ); lua_setfield( L, -2, "latency" );
			lua_pushnumber( L, ping_s ); lua_setfield( L, -2, "avg_latency" );
			lua_pushnumber( L, 0.0 ); lua_setfield( L, -2, "loss" );
			lua_pushnumber( L, 0.0 ); lua_setfield( L, -2, "choke" );
			lua_pushboolean( L, 0 ); lua_setfield( L, -2, "is_loopback" );
			lua_pushboolean( L, 0 ); lua_setfield( L, -2, "is_playback" );
			lua_pushboolean( L, 0 ); lua_setfield( L, -2, "is_timing_out" );
			lua_pushcfunction( L, []( lua_State* Ls ) -> int {
				lua_newtable( Ls );
				lua_pushstring( Ls, "" ); lua_setfield( Ls, -2, "address" );
				lua_pushstring( Ls, "" ); lua_setfield( Ls, -2, "name" );
				return 1;
			} );
			lua_setfield( L, -2, "get_server_info" );
			return 1;
		}

		// --- ESP builder userdata (esp.enemy / esp.team / esp.self) ---
		struct esp_group_ud {
			std::weak_ptr<esp_builder_entry> entry;
		};

		int esp_group_gc( lua_State* L )
		{
			auto* ud = static_cast<esp_group_ud*>( luaL_checkudata( L, 1, k_esp_group_mt ) );
			ud->~esp_group_ud( );
			return 0;
		}

		std::shared_ptr<esp_builder_entry> lock_esp( lua_State* L, int idx )
		{
			auto* ud = static_cast<esp_group_ud*>( luaL_checkudata( L, idx, k_esp_group_mt ) );
			auto sp = ud->entry.lock( );
			if ( !sp ) luaL_error( L, "expired esp group" );
			return sp;
		}

		int push_esp_group_ud( lua_State* L, const std::shared_ptr<esp_builder_entry>& entry )
		{
			auto* mem = lua_newuserdata( L, sizeof( esp_group_ud ) );
			new ( mem ) esp_group_ud{ entry };
			luaL_getmetatable( L, k_esp_group_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		int esp_group_get( lua_State* L )
		{
			lua_pushboolean( L, lock_esp( L, 1 )->enabled ? 1 : 0 );
			return 1;
		}

		int esp_group_set( lua_State* L )
		{
			lock_esp( L, 1 )->enabled = lua_toboolean( L, 2 ) != 0;
			return 0;
		}

		int esp_group_name( lua_State* L )
		{
			auto sp = lock_esp( L, 1 );
			if ( lua_type( L, 2 ) == LUA_TSTRING ) sp->name = lua_tostring( L, 2 );
			lua_pushstring( L, sp->name.c_str( ) );
			return 1;
		}

		int esp_group_create( lua_State* L )
		{
			auto sp = lock_esp( L, 1 );
			if ( !sp->sub_group )
			{
				sp->sub_group = std::make_shared<ui_group_state>( );
				sp->sub_group->name = sp->name;
			}
			return push_ui_group_ud( L, sp->sub_group );
		}

		int esp_register_builder( lua_State* L, esp_target_group target, esp_builder_kind kind )
		{
			auto* s = get_script( L );
			if ( !s ) return luaL_error( L, "esp builder called outside script context" );
			auto entry = std::make_shared<esp_builder_entry>( );
			entry->target = target;
			entry->kind = kind;
			entry->name = luaL_checkstring( L, 2 );
			if ( kind == esp_builder_kind::text )
			{
				if ( lua_type( L, 3 ) == LUA_TSTRING )
				{
					entry->preview = lua_tostring( L, 3 );
					if ( lua_isfunction( L, 4 ) )
					{
						lua_pushvalue( L, 4 );
						entry->fn_ref = luaL_ref( L, LUA_REGISTRYINDEX );
					}
				}
				else if ( lua_isfunction( L, 3 ) )
				{
					lua_pushvalue( L, 3 );
					entry->fn_ref = luaL_ref( L, LUA_REGISTRYINDEX );
				}
			}
			else if ( kind == esp_builder_kind::bar )
			{
				if ( lua_isfunction( L, 3 ) )
				{
					lua_pushvalue( L, 3 );
					entry->fn_ref = luaL_ref( L, LUA_REGISTRYINDEX );
				}
			}
			s->esp_builders.push_back( entry );
			return push_esp_group_ud( L, entry );
		}

		void push_esp_category( lua_State* L, esp_target_group target )
		{
			lua_newtable( L );
			lua_pushinteger( L, static_cast<int>( target ) );
			lua_pushcclosure( L, []( lua_State* Ls ) -> int {
				const auto t = static_cast<esp_target_group>( lua_tointeger( Ls, lua_upvalueindex( 1 ) ) );
				return esp_register_builder( Ls, t, esp_builder_kind::text );
			}, 1 );
			lua_setfield( L, -2, "new_text" );

			lua_pushinteger( L, static_cast<int>( target ) );
			lua_pushcclosure( L, []( lua_State* Ls ) -> int {
				const auto t = static_cast<esp_target_group>( lua_tointeger( Ls, lua_upvalueindex( 1 ) ) );
				return esp_register_builder( Ls, t, esp_builder_kind::bar );
			}, 1 );
			lua_setfield( L, -2, "new_bar" );

			lua_pushinteger( L, static_cast<int>( target ) );
			lua_pushcclosure( L, []( lua_State* Ls ) -> int {
				const auto t = static_cast<esp_target_group>( lua_tointeger( Ls, lua_upvalueindex( 1 ) ) );
				return esp_register_builder( Ls, t, esp_builder_kind::item );
			}, 1 );
			lua_setfield( L, -2, "new_item" );
		}

		// --- materials.* + Material userdata ---
		struct material_ud {
			std::string name;
			std::uintptr_t ptr{ 0 };
			lua_color tint{ 255, 255, 255, 255 };
			std::unordered_map<int, bool> flags;
			std::unordered_map<std::string, std::string> params;
		};

		int mat_gc( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			ud->~material_ud( );
			return 0;
		}

		int push_material_ud( lua_State* L, std::string name, std::uintptr_t ptr )
		{
			auto* mem = lua_newuserdata( L, sizeof( material_ud ) );
			new ( mem ) material_ud{ std::move( name ), ptr };
			luaL_getmetatable( L, k_material_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		int mat_get_name( lua_State* L )
		{
			const auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			lua_pushlstring( L, ud->name.data( ), ud->name.size( ) );
			return 1;
		}

		int mat_is_valid( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			if ( !ud->ptr ) ud->ptr = systems::materials::find_custom( ud->name );
			lua_pushboolean( L, ud->ptr != 0 ? 1 : 0 );
			return 1;
		}

		int mat_get_pointer( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			if ( !ud->ptr ) ud->ptr = systems::materials::find_custom( ud->name );
			if ( ud->ptr ) push_ffi_void_ptr( L, ud->ptr );
			else lua_pushnil( L );
			return 1;
		}

		int mat_color_modulate( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			if ( const auto* c = opt_color( L, 2 ) )
			{
				ud->tint = *c;
			}
			else if ( lua_isnumber( L, 2 ) )
			{
				double r = luaL_checknumber( L, 2 );
				double g = luaL_optnumber( L, 3, r );
				double b = luaL_optnumber( L, 4, g );
				double a = luaL_optnumber( L, 5, 1.0 );
				if ( r <= 1.0 && g <= 1.0 && b <= 1.0 ) { r *= 255.0; g *= 255.0; b *= 255.0; }
				if ( a <= 1.0 ) a *= 255.0;
				ud->tint = { static_cast<int>( r ), static_cast<int>( g ), static_cast<int>( b ), static_cast<int>( a ) };
			}
			return 0;
		}

		int mat_alpha_modulate( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			double a = luaL_checknumber( L, 2 );
			if ( a <= 1.0 ) a *= 255.0;
			ud->tint.a = static_cast<int>( std::clamp( a, 0.0, 255.0 ) );
			return 0;
		}

		int mat_var_flag( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			const int flag = static_cast<int>( luaL_checkinteger( L, 2 ) );
			if ( !lua_isnoneornil( L, 3 ) )
			{
				ud->flags[ flag ] = lua_toboolean( L, 3 ) != 0;
				return 0;
			}
			const auto it = ud->flags.find( flag );
			lua_pushboolean( L, ( it != ud->flags.end( ) && it->second ) ? 1 : 0 );
			return 1;
		}

		int mat_shader_param( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			const char* key = luaL_checkstring( L, 2 );
			if ( !lua_isnoneornil( L, 3 ) )
			{
				ud->params[ key ] = lua_tostring( L, 3 ) ? lua_tostring( L, 3 ) : "";
				return 0;
			}
			const auto it = ud->params.find( key );
			if ( it == ud->params.end( ) ) lua_pushnil( L );
			else lua_pushlstring( L, it->second.data( ), it->second.size( ) );
			return 1;
		}

		int mat_reset( lua_State* L )
		{
			auto* ud = static_cast<material_ud*>( luaL_checkudata( L, 1, k_material_mt ) );
			ud->tint = { 255, 255, 255, 255 };
			ud->flags.clear( );
			ud->params.clear( );
			return 0;
		}

		int l_materials_get( lua_State* L )
		{
			const std::string_view q = luaL_checkstring( L, 1 );
			const auto all = systems::materials::snapshot_all( );
			for ( const auto& [ name, ptr ] : all )
			{
				if ( name == q || name.find( q ) != std::string::npos )
					return push_material_ud( L, name, ptr );
			}
			lua_pushnil( L );
			return 1;
		}

		int l_materials_get_materials( lua_State* L )
		{
			const std::string_view partial = lua_type( L, 1 ) == LUA_TSTRING ? lua_tostring( L, 1 ) : "";
			const bool has_cb = lua_isfunction( L, 3 );
			const auto all = systems::materials::snapshot_all( );
			if ( !has_cb ) lua_newtable( L );
			int out_i = 1;
			for ( const auto& [ name, ptr ] : all )
			{
				if ( !partial.empty( ) && name.find( partial ) == std::string::npos ) continue;
				if ( has_cb )
				{
					lua_pushvalue( L, 3 );
					push_material_ud( L, name, ptr );
					safe_pcall( L, 1, 0, "materials.get_materials" );
				}
				else
				{
					push_material_ud( L, name, ptr );
					lua_rawseti( L, -2, out_i++ );
				}
			}
			return has_cb ? 0 : 1;
		}

		int l_materials_create( lua_State* L )
		{
			const std::string name = luaL_checkstring( L, 1 );
			const std::string kv3 = luaL_checkstring( L, 2 );
			systems::materials::request_custom( name, kv3 );
			return push_material_ud( L, name, systems::materials::find_custom( name ) );
		}

		// --- network.* (runtime dlopen libcurl.so.4, async worker + render-thread callback queue) ---
		struct curl_api {
			void* handle{ nullptr };
			void* ( *easy_init )( ){ nullptr };
			int ( *easy_setopt )( void*, int, ... ){ nullptr };
			int ( *easy_perform )( void* ){ nullptr };
			int ( *easy_getinfo )( void*, int, ... ){ nullptr };
			void ( *easy_cleanup )( void* ){ nullptr };
			void* ( *slist_append )( void*, const char* ){ nullptr };
			void ( *slist_free_all )( void* ){ nullptr };
			bool ready{ false };

			// Standard libcurl option/info constants (ABI-stable since curl 7.x/8.x)
			static constexpr int k_opt_url = 10002;
			static constexpr int k_opt_writedata = 10001;
			static constexpr int k_opt_writefunction = 20011;
			static constexpr int k_opt_headerdata = 10029;
			static constexpr int k_opt_headerfunction = 20079;
			static constexpr int k_opt_httpheader = 10023;
			static constexpr int k_opt_postfields = 10015;
			static constexpr int k_opt_postfieldsize = 60;
			static constexpr int k_opt_post = 47;
			static constexpr int k_opt_followlocation = 52;
			static constexpr int k_opt_timeout = 13;
			static constexpr int k_opt_nosignal = 99;
			static constexpr int k_opt_useragent = 10018;
			static constexpr int k_info_response_code = 0x200002;
		};

		const curl_api& get_curl( )
		{
			static curl_api api = []( ) {
				curl_api c{};
				c.handle = dlopen( "libcurl.so.4", RTLD_LAZY | RTLD_LOCAL );
				if ( !c.handle ) c.handle = dlopen( "libcurl-gnutls.so.4", RTLD_LAZY | RTLD_LOCAL );
				if ( !c.handle ) return c;
				c.easy_init = reinterpret_cast<decltype( c.easy_init )>( dlsym( c.handle, "curl_easy_init" ) );
				c.easy_setopt = reinterpret_cast<decltype( c.easy_setopt )>( dlsym( c.handle, "curl_easy_setopt" ) );
				c.easy_perform = reinterpret_cast<decltype( c.easy_perform )>( dlsym( c.handle, "curl_easy_perform" ) );
				c.easy_getinfo = reinterpret_cast<decltype( c.easy_getinfo )>( dlsym( c.handle, "curl_easy_getinfo" ) );
				c.easy_cleanup = reinterpret_cast<decltype( c.easy_cleanup )>( dlsym( c.handle, "curl_easy_cleanup" ) );
				c.slist_append = reinterpret_cast<decltype( c.slist_append )>( dlsym( c.handle, "curl_slist_append" ) );
				c.slist_free_all = reinterpret_cast<decltype( c.slist_free_all )>( dlsym( c.handle, "curl_slist_free_all" ) );
				c.ready = c.easy_init && c.easy_setopt && c.easy_perform && c.easy_getinfo && c.easy_cleanup;
				return c;
			}( );
			return api;
		}

		struct http_response {
			bool ok{ false };
			long status_code{ 0 };
			std::string body;
			std::unordered_map<std::string, std::string> headers;
		};

		constexpr std::size_t k_max_http_body = 4 * 1024 * 1024;

		std::size_t curl_write_body( char* ptr, std::size_t size, std::size_t nmemb, void* userdata )
		{
			auto* out = static_cast<std::string*>( userdata );
			const std::size_t bytes = size * nmemb;
			if ( out->size( ) + bytes > k_max_http_body ) return 0;
			out->append( ptr, bytes );
			return bytes;
		}

		std::size_t curl_write_header( char* ptr, std::size_t size, std::size_t nmemb, void* userdata )
		{
			auto* hdrs = static_cast<std::unordered_map<std::string, std::string>*>( userdata );
			const std::size_t bytes = size * nmemb;
			std::string line( ptr, bytes );
			while ( !line.empty( ) && ( line.back( ) == '\r' || line.back( ) == '\n' ) ) line.pop_back( );
			if ( const auto colon = line.find( ':' ); colon != std::string::npos )
			{
				std::string k = line.substr( 0, colon );
				std::string v = line.substr( colon + 1 );
				while ( !v.empty( ) && v.front( ) == ' ' ) v.erase( v.begin( ) );
				if ( hdrs->size( ) < 128 ) ( *hdrs )[ std::move( k ) ] = std::move( v );
			}
			return bytes;
		}

		http_response perform_http( const std::string& url, bool is_post, const std::string& post_body,
									const std::vector<std::string>& req_headers, long timeout_s )
		{
			http_response res{};
			const auto& c = get_curl( );
			if ( !c.ready ) return res;
			void* easy = c.easy_init( );
			if ( !easy ) return res;

			c.easy_setopt( easy, curl_api::k_opt_url, url.c_str( ) );
			c.easy_setopt( easy, curl_api::k_opt_nosignal, 1L );
			c.easy_setopt( easy, curl_api::k_opt_followlocation, 1L );
			c.easy_setopt( easy, curl_api::k_opt_timeout, timeout_s );
			c.easy_setopt( easy, curl_api::k_opt_useragent, "velocity-lua/1.0" );
			c.easy_setopt( easy, curl_api::k_opt_writefunction, &curl_write_body );
			c.easy_setopt( easy, curl_api::k_opt_writedata, &res.body );
			c.easy_setopt( easy, curl_api::k_opt_headerfunction, &curl_write_header );
			c.easy_setopt( easy, curl_api::k_opt_headerdata, &res.headers );

			if ( is_post )
			{
				c.easy_setopt( easy, curl_api::k_opt_post, 1L );
				c.easy_setopt( easy, curl_api::k_opt_postfields, post_body.data( ) );
				c.easy_setopt( easy, curl_api::k_opt_postfieldsize, static_cast<long>( post_body.size( ) ) );
			}

			void* slist = nullptr;
			if ( c.slist_append && !req_headers.empty( ) )
			{
				for ( const auto& h : req_headers )
					slist = c.slist_append( slist, h.c_str( ) );
				if ( slist ) c.easy_setopt( easy, curl_api::k_opt_httpheader, slist );
			}

			const int code = c.easy_perform( easy );
			if ( code == 0 )
			{
				res.ok = true;
				c.easy_getinfo( easy, curl_api::k_info_response_code, &res.status_code );
			}
			if ( slist && c.slist_free_all ) c.slist_free_all( slist );
			c.easy_cleanup( easy );
			return res;
		}

		std::mutex g_http_queue_mutex;
		std::vector<pending_http_callback> g_http_completed;
		std::atomic<int> g_http_inflight{ 0 };

		std::vector<std::string> parse_http_headers( lua_State* L, int idx )
		{
			std::vector<std::string> out;
			if ( !lua_istable( L, idx ) ) return out;
			lua_pushnil( L );
			while ( lua_next( L, idx ) != 0 )
			{
				if ( lua_type( L, -2 ) == LUA_TSTRING && lua_isstring( L, -1 ) )
				{
					const char* k = lua_tostring( L, -2 );
					const char* v = lua_tostring( L, -1 );
					out.push_back( std::string( k ) + ": " + v );
				}
				else if ( lua_type( L, -2 ) == LUA_TNUMBER && lua_type( L, -1 ) == LUA_TSTRING )
				{
					out.emplace_back( lua_tostring( L, -1 ) );
				}
				lua_pop( L, 1 );
			}
			return out;
		}

		int handle_network_request( lua_State* L, bool is_post )
		{
			const std::string url = luaL_checkstring( L, 1 );
			std::string post_body;
			int hdr_idx = 2;
			int cb_idx = 3;
			if ( is_post )
			{
				if ( lua_istable( L, 2 ) )
				{
					// Encode Lua table as form-urlencoded or JSON if stringified
					lua_getglobal( L, "json" );
					if ( lua_istable( L, -1 ) )
					{
						lua_getfield( L, -1, "stringify" );
						lua_pushvalue( L, 2 );
						if ( lua_pcall( L, 1, 1, 0 ) == 0 && lua_type( L, -1 ) == LUA_TSTRING )
						{
							std::size_t len = 0;
							const char* s = lua_tolstring( L, -1, &len );
							post_body.assign( s, len );
						}
						lua_pop( L, 1 );
					}
					lua_pop( L, 1 );
				}
				else if ( lua_type( L, 2 ) == LUA_TSTRING )
				{
					std::size_t len = 0;
					const char* s = lua_tolstring( L, 2, &len );
					post_body.assign( s, len );
				}
				hdr_idx = 3;
				cb_idx = 4;
			}

			// Support (url, callback) or (url, headers, callback)
			if ( lua_isfunction( L, hdr_idx ) )
			{
				cb_idx = hdr_idx;
				hdr_idx = 0;
			}
			auto headers = hdr_idx > 0 ? parse_http_headers( L, hdr_idx ) : std::vector<std::string>{};

			if ( lua_isfunction( L, cb_idx ) )
			{
				auto* s = get_script( L );
				if ( !s ) return 0;
				if ( g_http_inflight.load( std::memory_order_relaxed ) >= 8 )
				{
					if ( auto* h = get_host( L ) )
						h->push_log( s->name, "network: too many concurrent requests (limit 8)", true );
					return 0;
				}
				lua_pushvalue( L, cb_idx );
				const int fn_ref = luaL_ref( L, LUA_REGISTRYINDEX );
				const std::uint64_t gen = s->generation;
				g_http_inflight.fetch_add( 1, std::memory_order_relaxed );

				std::thread( [ url, is_post, post_body = std::move( post_body ), headers = std::move( headers ), gen, fn_ref ]( ) {
					auto resp = perform_http( url, is_post, post_body, headers, 10L );
					{
						std::lock_guard lock( g_http_queue_mutex );
						g_http_completed.push_back( pending_http_callback{
							gen, fn_ref, std::move( resp.body ), resp.status_code, resp.ok, std::move( resp.headers )
						} );
					}
					g_http_inflight.fetch_sub( 1, std::memory_order_relaxed );
				} ).detach( );
				return 0;
			}

			// Synchronous fallback (bounded 5s timeout)
			const auto resp = perform_http( url, is_post, post_body, headers, 5L );
			if ( !resp.ok )
			{
				lua_pushnil( L );
				lua_pushinteger( L, static_cast<lua_Integer>( resp.status_code ) );
				return 2;
			}
			lua_pushlstring( L, resp.body.data( ), resp.body.size( ) );
			lua_pushinteger( L, static_cast<lua_Integer>( resp.status_code ) );
			return 2;
		}

		int l_network_get( lua_State* L ) { return handle_network_request( L, false ); }
		int l_network_post( lua_State* L ) { return handle_network_request( L, true ); }

	} // namespace

	// --- FFI pointer helpers (full 64-bit precision via LuaJIT uint64_t/void*) ---
	void push_ffi_void_ptr( lua_State* L, std::uintptr_t addr )
	{
		lua_getfield( L, LUA_REGISTRYINDEX, "__vel_ptr_to_void" );
		if ( lua_isfunction( L, -1 ) )
		{
			const std::uint32_t lo = static_cast<std::uint32_t>( addr & 0xffffffffull );
			const std::uint32_t hi = static_cast<std::uint32_t>( ( addr >> 32 ) & 0xffffffffull );
			lua_pushnumber( L, static_cast<double>( lo ) );
			lua_pushnumber( L, static_cast<double>( hi ) );
			if ( lua_pcall( L, 2, 1, 0 ) == 0 ) return;
			lua_pop( L, 1 );
		}
		else
		{
			lua_pop( L, 1 );
		}
		lua_pushlightuserdata( L, reinterpret_cast<void*>( addr ) );
	}

	std::uintptr_t lua_to_ptr( lua_State* L, int idx )
	{
		if ( idx < 0 ) idx = lua_gettop( L ) + idx + 1;
		const int t = lua_type( L, idx );
		if ( t == LUA_TNIL || t == LUA_TNONE ) return 0;
		if ( t == LUA_TLIGHTUSERDATA ) return reinterpret_cast<std::uintptr_t>( lua_touserdata( L, idx ) );
		if ( t == LUA_TNUMBER ) return static_cast<std::uintptr_t>( lua_tonumber( L, idx ) );
		lua_getfield( L, LUA_REGISTRYINDEX, "__vel_void_to_u64" );
		if ( lua_isfunction( L, -1 ) )
		{
			lua_pushvalue( L, idx );
			if ( lua_pcall( L, 1, 2, 0 ) == 0 )
			{
				const auto lo = static_cast<std::uint64_t>( lua_tonumber( L, -2 ) );
				const auto hi = static_cast<std::uint64_t>( lua_tonumber( L, -1 ) );
				lua_pop( L, 2 );
				return static_cast<std::uintptr_t>( ( hi << 32 ) | ( lo & 0xffffffffull ) );
			}
			lua_pop( L, 1 );
		}
		else
		{
			lua_pop( L, 1 );
		}
		return 0;
	}

	void register_ffi_helpers( lua_State* L )
	{
		// Preload LuaJIT ffi into global `ffi` while keeping `require("ffi")` working
		static constexpr const char* k_ffi_bootstrap = R"LUA(
local ok, ffi = pcall(require, "ffi")
if not ok or not ffi then return end
_G.ffi = ffi

local _u64_hi = ffi.cast("uintptr_t", 0x100000000ULL)
local function _ptr_to_void(lo, hi)
    local v = ffi.cast("uintptr_t", hi) * _u64_hi + ffi.cast("uintptr_t", lo)
    return ffi.cast("void*", v)
end

local function _void_to_u64(ptr)
    if ptr == nil then return 0, 0 end
    local v = ffi.cast("uintptr_t", ptr)
    local lo = tonumber(v % _u64_hi)
    local hi = tonumber(v / _u64_hi)
    return lo, hi
end

local function _sanitize_ctype(ct)
    if type(ct) ~= "string" then return ct end
    -- Strip Windows-only calling convention annotations for Linux x86-64 System V ABI
    ct = ct:gsub("__thiscall", ""):gsub("__stdcall", ""):gsub("__fastcall", ""):gsub("__cdecl", "")
    return ct
end

local function _make_vfunc_type(ct)
    ct = _sanitize_ctype(ct)
    -- Convert Neverlose "ret(__thiscall*)(args...)" or "ret(*)(args...)" into castable function pointer typedef
    if ct:find("%(%s*%*+%s*%)") then
        return ffi.typeof(ct)
    end
    -- Shorthand "int(void*, int)" -> "int(*)(void*, int)"
    local ret, rest = ct:match("^%s*(.-)%s*(%b())%s*$")
    if ret and rest then
        return ffi.typeof(ret .. "(*)" .. rest)
    end
    return ffi.typeof(ct)
end

if type(_G.utils) == "table" then
    _G.utils.get_vfunc = function(a, b, c, d)
        -- 4-arg form: utils.get_vfunc(module, interface_name, index, ctype)
        if type(a) == "string" and type(b) == "string" then
            local iface = _G.utils.create_interface(a, b)
            if not iface then return nil end
            local idx = tonumber(c)
            local fn_t = _make_vfunc_type(d)
            local vt = ffi.cast("void***", iface)[0]
            if vt == nil then return nil end
            local fn = ffi.cast(fn_t, vt[idx])
            return function(...)
                return fn(iface, ...)
            end
        end
        -- 2-arg form: utils.get_vfunc(index, ctype) -> function(this_ptr, ...)
        local idx = tonumber(a)
        local fn_t = _make_vfunc_type(b)
        return function(ptr, ...)
            if ptr == nil then return nil end
            local raw = ptr
            if type(ptr) == "userdata" then
                local okp, p0 = pcall(function() return ptr[0] end)
                if okp and p0 ~= nil then raw = p0 end
            end
            local vt = ffi.cast("void***", raw)[0]
            if vt == nil then return nil end
            return ffi.cast(fn_t, vt[idx])(raw, ...)
        end
    end
end

return _ptr_to_void, _void_to_u64
)LUA";

		if ( luaL_loadstring( L, k_ffi_bootstrap ) == 0 && lua_pcall( L, 0, 2, 0 ) == 0 )
		{
			if ( lua_isfunction( L, -2 ) && lua_isfunction( L, -1 ) )
			{
				lua_setfield( L, LUA_REGISTRYINDEX, "__vel_void_to_u64" );
				lua_setfield( L, LUA_REGISTRYINDEX, "__vel_ptr_to_void" );
			}
			else
			{
				lua_pop( L, 2 );
			}
		}
		else
		{
			const char* err = lua_tostring( L, -1 );
			velocity::debug::log( "[lua] ffi bootstrap warning: %s", err ? err : "unknown" );
			lua_pop( L, 1 );
		}
	}

	void dispatch_pending_http( script_instance& script )
	{
		if ( !script.L ) return;
		std::vector<pending_http_callback> mine;
		{
			std::lock_guard lock( g_http_queue_mutex );
			for ( auto it = g_http_completed.begin( ); it != g_http_completed.end( ); )
			{
				if ( it->script_generation == script.generation )
				{
					mine.push_back( std::move( *it ) );
					it = g_http_completed.erase( it );
				}
				else
				{
					++it;
				}
			}
		}
		lua_State* L = script.L;
		for ( auto& cb : mine )
		{
			lua_rawgeti( L, LUA_REGISTRYINDEX, cb.fn_ref );
			luaL_unref( L, LUA_REGISTRYINDEX, cb.fn_ref );
			if ( !lua_isfunction( L, -1 ) )
			{
				lua_pop( L, 1 );
				continue;
			}
			if ( cb.ok )
				lua_pushlstring( L, cb.body.data( ), cb.body.size( ) );
			else
				lua_pushnil( L );
			lua_pushinteger( L, static_cast<lua_Integer>( cb.status_code ) );
			lua_newtable( L );
			for ( const auto& [ k, v ] : cb.headers )
			{
				lua_pushlstring( L, v.data( ), v.size( ) );
				lua_setfield( L, -2, k.c_str( ) );
			}
			safe_pcall( L, 3, 0, "network.callback" );
		}
	}

	void render_script_esp_builders( script_instance& script )
	{
		if ( !script.L || script.esp_builders.empty( ) ) return;
		const auto& frames = velocity::game::player_frames( );
		if ( frames.empty( ) ) return;
		const auto lp = velocity::game::latest_local_player( );
		const auto view = velocity::game::runtime_entities( );
		auto& dl = xdraw::get( xdraw::layer::middle );
		lua_State* L = script.L;

		if ( auto* f = rendering::g_fonts.inter_medium[ rendering::fonts::size::petite ] )
			xdraw::push_font( f );

		for ( const auto& pf : frames )
		{
			const auto b = velocity::game::project_bounds( pf );
			if ( !b.valid ) continue;

			esp_target_group cat = esp_target_group::enemy;
			if ( lp )
			{
				if ( pf.pawn == lp->pawn_handle ) cat = esp_target_group::self;
				else if ( !lp->other_team( pf.team ) ) cat = esp_target_group::team;
			}

			std::uintptr_t obj = 0, ident = 0;
			int idx = static_cast<int>( pf.pawn & 0x7fffu );
			if ( view )
			{
				if ( const auto rec = view->by_handle( pf.pawn ) )
				{
					obj = rec->object;
					ident = rec->identity;
					idx = static_cast<int>( view->handle_index( rec->handle ) );
				}
			}

			float right_y = b.min.y;
			int bar_slot = 0;

			for ( const auto& eb : script.esp_builders )
			{
				if ( !eb || !eb->enabled || eb->target != cat || eb->fn_ref == LUA_NOREF ) continue;

				lua_rawgeti( L, LUA_REGISTRYINDEX, eb->fn_ref );
				if ( !lua_isfunction( L, -1 ) ) { lua_pop( L, 1 ); continue; }
				push_entity_ud( L, pf.pawn, obj, ident, idx );

				if ( eb->kind == esp_builder_kind::text )
				{
					if ( safe_pcall( L, 1, 2, "esp.new_text" ) )
					{
						if ( lua_type( L, -2 ) == LUA_TSTRING )
						{
							const char* txt = lua_tostring( L, -2 );
							xdraw::color col{ 240, 244, 255, 255 };
							if ( const auto* c = opt_color( L, -1 ) ) col = c->to_xdraw( );
							const auto [ tw, th ] = xdraw::measure_text( txt );
							( void )tw;
							dl.text( b.max.x + 5.0f, right_y + 1.0f, txt, xdraw::color{ 0, 0, 0, 180 } );
							dl.text( b.max.x + 4.0f, right_y, txt, col );
							right_y += th + 1.0f;
						}
						lua_pop( L, 2 );
					}
				}
				else if ( eb->kind == esp_builder_kind::bar )
				{
					if ( safe_pcall( L, 1, 3, "esp.new_bar" ) )
					{
						float frac = -1.0f;
						std::string bar_txt;
						xdraw::color col{ 120, 210, 255, 255 };
						if ( lua_istable( L, -3 ) )
						{
							lua_getfield( L, -3, "value" );
							if ( lua_isnumber( L, -1 ) ) frac = static_cast<float>( lua_tonumber( L, -1 ) );
							lua_pop( L, 1 );
							lua_getfield( L, -3, "text" );
							if ( lua_type( L, -1 ) == LUA_TSTRING ) bar_txt = lua_tostring( L, -1 );
							lua_pop( L, 1 );
							lua_getfield( L, -3, "color" );
							if ( const auto* c = opt_color( L, -1 ) ) col = c->to_xdraw( );
							lua_pop( L, 1 );
						}
						else if ( lua_isnumber( L, -3 ) )
						{
							frac = static_cast<float>( lua_tonumber( L, -3 ) );
							if ( lua_type( L, -2 ) == LUA_TSTRING ) bar_txt = lua_tostring( L, -2 );
							if ( const auto* c = opt_color( L, -1 ) ) col = c->to_xdraw( );
						}
						lua_pop( L, 3 );

						if ( frac >= 0.0f )
						{
							frac = std::clamp( frac, 0.0f, 1.0f );
							const float bh = std::max( 4.0f, b.height( ) );
							const float bx = b.min.x - 6.0f - static_cast<float>( bar_slot ) * 5.0f;
							const float fill_h = bh * frac;
							dl.rect_filled( bx - 1.0f, b.min.y - 1.0f, 4.0f, bh + 2.0f, xdraw::color{ 0, 0, 0, 175 } );
							dl.rect_filled( bx, b.max.y - fill_h, 2.0f, fill_h, col );
							if ( !bar_txt.empty( ) )
							{
								dl.text( bx - 2.0f, b.max.y - fill_h - 6.0f, bar_txt, xdraw::color{ 255, 255, 255, 235 } );
							}
							++bar_slot;
						}
					}
				}
			}
		}

		if ( rendering::g_fonts.inter_medium[ rendering::fonts::size::petite ] )
			xdraw::pop_font( );
	}

	void register_game_modules( lua_State* L )
	{
		// Entity metatable
		static constexpr luaL_Reg ent_methods[]{
			{ "is_valid", ent_is_valid },
			{ "is_player", ent_is_player },
			{ "is_weapon", ent_is_weapon },
			{ "is_dormant", ent_is_dormant },
			{ "is_alive", ent_is_alive },
			{ "is_enemy", ent_is_enemy },
			{ "is_visible", ent_is_visible },
			{ "get_index", ent_get_index },
			{ "get_handle", ent_get_handle },
			{ "get_name", ent_get_name },
			{ "get_classname", ent_get_classname },
			{ "get_origin", ent_get_origin },
			{ "get_angles", ent_get_angles },
			{ "get_velocity", ent_get_velocity },
			{ "get_eye_position", ent_get_eye_position },
			{ "get_bbox", ent_get_bbox },
			{ "get_bone_position", ent_get_bone_position },
			{ "get_hitbox_position", ent_get_hitbox_position },
			{ "get_player_weapon", ent_get_player_weapon },
			{ "get_weapon_name", ent_get_weapon_name },
			{ "get_weapon_info", ent_get_weapon_info },
			{ "get_player_info", ent_get_player_info },
			{ "get_network_state", ent_get_network_state },
			{ nullptr, nullptr }
		};
		luaL_newmetatable( L, k_entity_mt );
		lua_newtable( L );
		for ( const auto& m : ent_methods )
		{
			if ( !m.name ) break;
			lua_pushcfunction( L, m.func );
			lua_setfield( L, -2, m.name );
		}
		lua_setfield( L, -2, "__methods" );
		lua_pushcfunction( L, ent_index ); lua_setfield( L, -2, "__index" );
		lua_pushcfunction( L, ent_eq ); lua_setfield( L, -2, "__eq" );
		lua_pushcfunction( L, ent_tostring ); lua_setfield( L, -2, "__tostring" );
		lua_pop( L, 1 );

		// entity global table
		lua_newtable( L );
		lua_pushcfunction( L, l_entity_get_local_player ); lua_setfield( L, -2, "get_local_player" );
		lua_pushcfunction( L, l_entity_get_players ); lua_setfield( L, -2, "get_players" );
		lua_pushcfunction( L, l_entity_get ); lua_setfield( L, -2, "get" );
		lua_pushcfunction( L, l_entity_get_entities ); lua_setfield( L, -2, "get_entities" );
		lua_setglobal( L, "entity" );

		// Trace metatable
		luaL_newmetatable( L, k_trace_mt );
		lua_pushcfunction( L, trace_index ); lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		// Extend existing `utils` global with low-level RE, tracing & net_channel
		lua_getglobal( L, "utils" );
		if ( !lua_istable( L, -1 ) )
		{
			lua_pop( L, 1 );
			lua_newtable( L );
			lua_pushvalue( L, -1 );
			lua_setglobal( L, "utils" );
		}
		static constexpr luaL_Reg extra_utils[]{
			{ "opcode_scan", l_utils_opcode_scan },
			{ "create_interface", l_utils_create_interface },
			{ "get_module_base", l_utils_get_module_base },
			{ "get_export", l_utils_get_export },
			{ "get_vtable", l_utils_get_vtable },
			{ "get_netvar_offset", l_utils_get_netvar_offset },
			{ "trace_line", l_utils_trace_line },
			{ "trace_hull", l_utils_trace_hull },
			{ "net_channel", l_utils_net_channel },
			{ nullptr, nullptr }
		};
		for ( const auto& f : extra_utils )
		{
			if ( !f.name ) break;
			lua_pushcfunction( L, f.func );
			lua_setfield( L, -2, f.name );
		}
		lua_pop( L, 1 );

		// ESPGroup metatable & esp global
		luaL_newmetatable( L, k_esp_group_mt );
		lua_pushcfunction( L, esp_group_gc ); lua_setfield( L, -2, "__gc" );
		lua_newtable( L );
		lua_pushcfunction( L, esp_group_get ); lua_setfield( L, -2, "get" );
		lua_pushcfunction( L, esp_group_set ); lua_setfield( L, -2, "set" );
		lua_pushcfunction( L, esp_group_name ); lua_setfield( L, -2, "name" );
		lua_pushcfunction( L, esp_group_create ); lua_setfield( L, -2, "create" );
		lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		lua_newtable( L );
		push_esp_category( L, esp_target_group::enemy ); lua_setfield( L, -2, "enemy" );
		push_esp_category( L, esp_target_group::team ); lua_setfield( L, -2, "team" );
		push_esp_category( L, esp_target_group::self ); lua_setfield( L, -2, "self" );
		lua_setglobal( L, "esp" );

		// Material metatable & materials global
		static constexpr luaL_Reg mat_methods[]{
			{ "get_name", mat_get_name },
			{ "is_valid", mat_is_valid },
			{ "get_pointer", mat_get_pointer },
			{ "color_modulate", mat_color_modulate },
			{ "alpha_modulate", mat_alpha_modulate },
			{ "var_flag", mat_var_flag },
			{ "shader_param", mat_shader_param },
			{ "reset", mat_reset },
			{ nullptr, nullptr }
		};
		luaL_newmetatable( L, k_material_mt );
		lua_pushcfunction( L, mat_gc ); lua_setfield( L, -2, "__gc" );
		lua_newtable( L );
		for ( const auto& m : mat_methods )
		{
			if ( !m.name ) break;
			lua_pushcfunction( L, m.func );
			lua_setfield( L, -2, m.name );
		}
		lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		lua_newtable( L );
		lua_pushcfunction( L, l_materials_get ); lua_setfield( L, -2, "get" );
		lua_pushcfunction( L, l_materials_get_materials ); lua_setfield( L, -2, "get_materials" );
		lua_pushcfunction( L, l_materials_create ); lua_setfield( L, -2, "create" );
		lua_setglobal( L, "materials" );

		// network global
		lua_newtable( L );
		lua_pushcfunction( L, l_network_get ); lua_setfield( L, -2, "get" );
		lua_pushcfunction( L, l_network_post ); lua_setfield( L, -2, "post" );
		lua_setglobal( L, "network" );
	}

} // namespace velocity::lua::detail
