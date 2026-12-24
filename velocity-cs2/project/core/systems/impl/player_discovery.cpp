
// ================================================================================
// Exclusive release:
// TG Bot: t.me/imguisource_bot
// TG 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// TG 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/player_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/weapon_data.hpp>
#include <utilities/fnv1a.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <dlfcn.h>
#include <map>
#include <memory>
namespace velocity::game {
	namespace {
		constexpr std::string_view bone_method = "48 89 df e8 ? ? ? ? 44 0f b7 bb ? ? ? ? 66 41 0f 6e 8d ? ? ? ? 48 89 df 48 8b 83 ? ? ? ? 4c 8b b3 ? ? ? ?";
		constexpr std::string_view bone_copy = "e8 ? ? ? ? 41 0f b7 44 24 10 44 0f b7 ab ? ? ? ? 48 8b 8b ? ? ? ? 49 8b 7c 24 08 4c 8b 83 ? ? ? ? 41 39 c5 44 0f 4f e8";
		constexpr std::string_view copy_stride = "49 63 d5 4c 89 c6 48 c1 e2 ? e8 ? ? ? ?";
		constexpr std::string_view bone_bias = "48 8b b5 ? ? ? ? 45 31 c0 45 31 ff 48 83 c6 ?";
		constexpr std::string_view bone_position = "f3 0f 10 4e ? 48 8d 7d ? 4c 89 85 ? ? ? ? f3 0f 10 46 ? 48 8d 95 ? ? ? ? 66 0f 3a 21 46 ? 10";
		constexpr std::string_view bone_advance = "41 83 c7 01 49 83 c0 ? 48 83 c6 ? 45 39 e7 0f 85 ? ? ? ?";
		std::atomic<bool> ready{};
		player_esp_layout binding;
		std::uint32_t word( std::span<const std::byte> code, unsigned at ) { std::uint32_t value{}; std::memcpy( &value, code.data( ) + at, 4 ); return value; }
		unsigned byte( std::span<const std::byte> code, unsigned at ) { return std::to_integer<unsigned>( code[ at ] ); }
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool executable = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && ( !executable || segment.executable ) && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		std::uintptr_t nearby( const memory::module& module, std::uintptr_t start, unsigned length, std::string_view pattern )
		{
			if ( !start || start > UINTPTR_MAX - length ) return 0;
			auto region = module;
			for ( auto& segment : region.segments ) { segment.begin = std::max( segment.begin, start ); segment.end = std::min( segment.end, start + length ); }
			// Most vtable methods are expected not to contain the anchor. A miss in
			// one candidate is not a failed module-wide binding discovery.
			const auto matches = memory::find_patterns( region, pattern );
			return matches.size( ) == 1 ? matches.front( ) : 0;
		}
		std::uintptr_t call( const memory::module& module, std::uintptr_t site )
		{
			std::array<std::byte, 5> code;
			return contains( module, site, 5, true ) && memory::copy_read( site, code.data( ), code.size( ) ) ? memory::resolve_in_bytes( code, "> e8 ? ? ? ?", site ) : 0;
		}
		std::optional<player_esp_layout> discover( const memory::module& module )
		{
			player_esp_layout layout;
			layout.controller_vtable = memory::find_vtable_by_rtti( module.base, "CCSPlayerController" );
			layout.pawn_vtable = memory::find_vtable_by_rtti( module.base, "C_CSPlayerPawn" );
			const auto bones = discover_bone_layout( module );
			const auto vdata = discover_weapon_vdata_offset( module );
			if ( !layout.controller_vtable || !layout.pawn_vtable || !bones || !vdata ) return {};
			layout.bones = *bones; layout.vdata = *vdata;
			struct request { const char* owner; const char* name; std::uint32_t player_esp_layout::* member; unsigned width; };
			constexpr request fields[]{
				{ "CCSPlayerController", "m_hPlayerPawn", &player_esp_layout::pawn_handle, 4 },
				{ "C_BaseEntity", "m_iHealth", &player_esp_layout::health, 4 },
				{ "C_BaseEntity", "m_lifeState", &player_esp_layout::life, 1 },
				{ "C_BaseEntity", "m_iTeamNum", &player_esp_layout::team, 1 },
				{ "C_BaseEntity", "m_pGameSceneNode", &player_esp_layout::scene, 8 },
				{ "CGameSceneNode", "m_vecAbsOrigin", &player_esp_layout::origin, 12 },
				{ "C_BaseEntity", "m_pCollision", &player_esp_layout::collision, 8 },
				{ "CCollisionProperty", "m_vecMins", &player_esp_layout::mins, 12 },
				{ "CCollisionProperty", "m_vecMaxs", &player_esp_layout::maxs, 12 },
				{ "CCSPlayerController", "m_sSanitizedPlayerName", &player_esp_layout::name, 8 },
				{ "CCSPlayerController", "m_pInGameMoneyServices", &player_esp_layout::money_services, 8 },
				{ "CCSPlayerController_InGameMoneyServices", "m_iAccount", &player_esp_layout::money, 4 },
				{ "CCSPlayerController", "m_iPing", &player_esp_layout::ping, 4 },
				{ "C_CSPlayerPawn", "m_ArmorValue", &player_esp_layout::armor, 4 },
				{ "C_BasePlayerPawn", "m_pItemServices", &player_esp_layout::item_services, 8 },
				{ "CCSPlayer_ItemServices", "m_bHasHelmet", &player_esp_layout::helmet, 1 },
				{ "CCSPlayer_ItemServices", "m_bHasDefuser", &player_esp_layout::defuser, 1 },
				{ "C_CSPlayerPawn", "m_bIsScoped", &player_esp_layout::scoped, 1 },
				{ "C_CSPlayerPawn", "m_bIsDefusing", &player_esp_layout::defusing, 1 },
				{ "C_CSPlayerPawnBase", "m_flFlashBangTime", &player_esp_layout::flash, 4 },
				{ "C_BasePlayerPawn", "m_pWeaponServices", &player_esp_layout::weapon_services, 8 },
				{ "CPlayer_WeaponServices", "m_hActiveWeapon", &player_esp_layout::active_weapon, 4 },
				{ "C_BasePlayerWeapon", "m_iClip1", &player_esp_layout::clip, 4 },
				{ "CBasePlayerWeaponVData", "m_iMaxClip1", &player_esp_layout::max_clip, 4 },
				{ "CCSWeaponBaseVData", "m_szName", &player_esp_layout::weapon_name, 8 }
			};
			std::map<std::string_view, systems::schema_class> owners;
			for ( const auto& field : fields )
			{
				auto owner = owners.find( field.owner );
				if ( owner == owners.end( ) )
				{
					const auto type = systems::discover_schema_class( module, field.owner );
					if ( !type ) return {};
					owner = owners.emplace( field.owner, *type ).first;
				}
				const auto value = owner->second.fields.find( fnv1a::runtime_hash( field.name ) );
				if ( owner->second.size < field.width || value == owner->second.fields.end( ) || value->second > owner->second.size - field.width ) return {};
				layout.*field.member = value->second;
			}
			return layout;
		}
	}
	std::optional<bone_layout> decode_bone_layout( std::span<const std::byte> method, std::span<const std::byte> copy, std::span<const std::byte> stride, std::span<const std::byte> bias, std::span<const std::byte> position, std::span<const std::byte> advance, std::uint32_t model_offset, std::uint32_t model_size )
	{
		if ( method.size( ) != 42 || copy.size( ) != 45 || stride.size( ) != 15 || bias.size( ) != 17 || position.size( ) != 35 || advance.size( ) != 21 || memory::resolve_in_bytes( method, bone_method, 1 ) != 1 || memory::resolve_in_bytes( copy, bone_copy, 1 ) != 1 || memory::resolve_in_bytes( stride, copy_stride, 1 ) != 1 || memory::resolve_in_bytes( bias, bone_bias, 1 ) != 1 || memory::resolve_in_bytes( position, bone_position, 1 ) != 1 || memory::resolve_in_bytes( advance, bone_advance, 1 ) != 1 ) return {};
		const auto cache = word( method, 31 ), count = word( method, 12 ), flags = word( method, 38 );
		if ( cache != word( copy, 34 ) || count != word( copy, 15 ) || flags != word( copy, 22 ) || model_size < 8 || model_offset > UINT32_MAX - model_size ) return {};
		const auto end = model_offset + model_size;
		if ( cache < model_offset || cache > end - 8 || cache % 8 || count < model_offset || count > end - 2 || count % 2 || flags < model_offset || flags > end - 8 || flags % 8 || ( count < cache + 8 && cache < count + 2 ) || flags == cache || ( count < flags + 8 && flags < count + 2 ) ) return {};
		const auto shift = byte( stride, 9 );
		if ( shift < 4 || shift > 6 || byte( advance, 11 ) != ( 1u << shift ) ) return {};
		const auto start = int( byte( bias, 16 ) ) + std::int8_t( byte( position, 20 ) );
		if ( byte( bias, 16 ) >= 128 || start < 0 || unsigned( start ) + 12 > ( 1u << shift ) || std::int8_t( byte( position, 33 ) ) != std::int8_t( byte( position, 20 ) ) + 4 || std::int8_t( byte( position, 4 ) ) != std::int8_t( byte( position, 20 ) ) + 8 ) return {};
		return bone_layout{ cache, count, 1u << shift, unsigned( start ) };
	}
	std::optional<bone_layout> discover_bone_layout( const memory::module& module )
	{
		const auto skeleton = systems::discover_schema_class( module, "CSkeletonInstance" ), model = systems::discover_schema_class( module, "CModelState" );
		const auto table = memory::find_vtable_by_rtti( module.base, "CSkeletonInstance" );
		if ( !skeleton || !model || !table ) return {};
		const auto state = skeleton->fields.find( fnv1a::runtime_hash( "m_modelState" ) );
		if ( state == skeleton->fields.end( ) || model->size > skeleton->size || state->second > skeleton->size - model->size ) return {};
		std::uintptr_t method{}, anchor{};
		for ( unsigned i = 0; i < 256; ++i )
		{
			if ( !contains( module, table + i * 8, 8 ) ) return {};
			const auto target = memory::safe_read<std::uintptr_t>( table + i * 8 ).value_or( 0 );
			if ( !contains( module, target, 1, true ) ) break;
			const auto candidate = nearby( module, target, 128, bone_method );
			if ( candidate ) { if ( method ) return {}; method = target; anchor = candidate; }
		}
		if ( !method || !contains( module, call( module, anchor + 3 ), 1, true ) ) return {};
		const auto bias = nearby( module, method, 1024, bone_bias ), pos = nearby( module, method, 1024, bone_position ), advance = nearby( module, method, 1024, bone_advance );
		std::array<std::byte, 42> a; std::array<std::byte, 17> d; std::array<std::byte, 35> e; std::array<std::byte, 21> f;
		if ( !bias || !pos || !advance || !memory::copy_read( anchor, a.data( ), a.size( ) ) || !memory::copy_read( bias, d.data( ), d.size( ) ) || !memory::copy_read( pos, e.data( ), e.size( ) ) || !memory::copy_read( advance, f.data( ), f.size( ) ) ) return {};
		std::optional<bone_layout> result;
		for ( const auto copy : memory::find_patterns( module, bone_copy ) )
		{
			if ( call( module, anchor + 3 ) != call( module, copy ) ) continue;
			const auto stride = nearby( module, copy, 160, copy_stride );
			std::array<std::byte, 45> b; std::array<std::byte, 15> c;
			if ( !stride || !memory::copy_read( copy, b.data( ), b.size( ) ) || !memory::copy_read( stride, c.data( ), c.size( ) ) ) return {};
			const auto found = decode_bone_layout( a, b, c, d, e, f, state->second, model->size );
			if ( !found || ( result && ( found->cache != result->cache || found->count != result->count || found->stride != result->stride || found->position != result->position ) ) ) return {};
			result = found;
		}
		return result;
	}
	void poll_player_bindings( )
	{
		if ( ready.load( std::memory_order_acquire ) ) return;
		static std::uintptr_t rejected_base{}; static std::string rejected_build;
		const auto module = memory::find_module( "libclient.so" );
		if ( !module || ( module->base == rejected_base && module->build_id == rejected_build ) ) return;
		std::unique_ptr<void, int ( * )( void* )> hold( dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ), &dlclose );
		if ( !hold ) return;
		const auto retained = memory::find_module( module->path );
		if ( !retained || retained->base != module->base || retained->build_id != module->build_id ) return;
		const auto found = discover( *retained );
		if ( !found ) { rejected_base = module->base; rejected_build = module->build_id; std::fprintf( stderr, "[velocity] native player ESP discovery rejected: schema/RTTI/bone/VData paths missing or ambiguous\n" ); return; }
		binding = *found; ( void )hold.release( ); ready.store( true, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native player ESP binding: bones=%x count=%x stride=%x position=%x vdata=%x; runtime schema/RTTI\n", binding.bones.cache, binding.bones.count, binding.bones.stride, binding.bones.position, binding.vdata );
	}
	const player_esp_layout* current_player_bindings( ) { return ready.load( std::memory_order_acquire ) ? &binding : nullptr; }
}
