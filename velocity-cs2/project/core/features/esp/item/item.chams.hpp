
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/schemas.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/addresses/chams_items_data.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

namespace features::esp::item {

	inline std::optional<unsigned> dropped_chams_group( std::uintptr_t entity, std::uintptr_t client, bool current_chams_build = false )
	{
		const auto table = memory::safe_read<std::uintptr_t>( entity );
		if ( !table || *table < client ) return { };
		const auto relative = *table - client;
		unsigned group = 6;
		if ( current_chams_build )
		{
			const auto& known = linux_chams_data::item_bindings;
			const auto binding = std::lower_bound( known.begin( ), known.end( ), relative, []( const auto& a, std::uintptr_t value ) { return a.vtable_rva < value; } );
			if ( binding != known.end( ) && binding->vtable_rva == relative ) group = binding->group;
		}
		else
		{
			const auto& known = linux_visual_data::item_bindings;
			const auto binding = std::lower_bound( known.begin( ), known.end( ), relative, []( const auto& a, std::uintptr_t value ) { return a.vtable_rva < value; } );
			if ( binding != known.end( ) && binding->vtable_rva == relative ) group = binding->group;
		}
		if ( group >= 6 ) return { };
		constexpr auto owner_offset = systems::schemas::lookup( "C_BaseEntity", "m_hOwnerEntity" );
		constexpr auto scene_offset = systems::schemas::lookup( "C_BaseEntity", "m_pGameSceneNode" );
		constexpr auto parent_offset = systems::schemas::lookup( "CGameSceneNode", "m_pParent" );
		constexpr auto dormant_offset = systems::schemas::lookup( "CGameSceneNode", "m_bDormant" );
		static_assert( owner_offset && scene_offset && parent_offset && dormant_offset );
		const auto owner = memory::safe_read<std::uint32_t>( entity + owner_offset );
		if ( !owner || ( *owner && *owner != 0xffffffff ) ) return { };
		const auto scene = memory::safe_read<std::uintptr_t>( entity + scene_offset ).value_or( 0 );
		if ( !scene ) return { };
		const auto parent = memory::safe_read<std::uintptr_t>( scene + parent_offset );
		const auto dormant = memory::safe_read<bool>( scene + dormant_offset );
		if ( !parent || *parent || !dormant || *dormant ) return { };
		return group;
	}

	// Classify through the live Itanium typeinfo rather than an old vtable RVA.
	inline std::optional<unsigned> runtime_chams_group( std::uintptr_t entity, const memory::module& client )
	{
		const auto table = memory::safe_read<std::uintptr_t>( entity ).value_or( 0 );
		auto in_client = [&]( std::uintptr_t p, std::size_t n ) { return std::any_of( client.segments.begin( ), client.segments.end( ), [&]( const auto& seg ) { return seg.readable && p >= seg.begin && p <= seg.end && n <= seg.end - p; } ); };
		if ( table < 16 || !in_client( table - 16, 16 ) ) return {};
		static std::shared_mutex mutex;
		static std::unordered_map<std::uintptr_t, int> types;
		int group = -1;
		bool cached = false;
		{
			std::shared_lock lock( mutex );
			const auto known = types.find( table );
			if ( known != types.end( ) ) { group = known->second; cached = true; }
		}
		if ( !cached ) {
				const auto info = memory::safe_read<std::uintptr_t>( table - 8 ).value_or( 0 );
				const auto name_ptr = in_client( info, 16 ) ? memory::safe_read<std::uintptr_t>( info + 8 ).value_or( 0 ) : 0;
				const auto name = in_client( name_ptr, 1 ) ? memory::read_string( name_ptr, 80 ) : std::string{};
				static constexpr std::pair<std::string_view, unsigned> classes[]{
            {"8C_DEagle", 0},
            {"13C_WeaponElite", 0},
            {"17C_WeaponFiveSeven", 0},
            {"13C_WeaponGlock", 0},
            {"15C_WeaponHKP2000", 0},
            {"19C_WeaponUSPSilencer", 0},
            {"12C_WeaponP250", 0},
            {"13C_WeaponCZ75a", 0},
            {"12C_WeaponTec9", 0},
            {"16C_WeaponRevolver", 0},
            {"13C_WeaponMAC10", 1},
            {"13C_WeaponMP5SD", 1},
            {"11C_WeaponMP7", 1},
            {"11C_WeaponMP9", 1},
            {"13C_WeaponBizon", 1},
            {"11C_WeaponP90", 1},
            {"13C_WeaponUMP45", 1},
            {"6C_AK47", 2},
            {"12C_WeaponM4A1", 2},
            {"20C_WeaponM4A1Silencer", 2},
            {"11C_WeaponAug", 2},
            {"13C_WeaponFamas", 2},
            {"15C_WeaponGalilAR", 2},
            {"13C_WeaponSG556", 2},
            {"12C_WeaponNOVA", 3},
            {"16C_WeaponSawedoff", 3},
            {"14C_WeaponXM1014", 3},
            {"12C_WeaponMag7", 3},
            {"11C_WeaponAWP", 4},
            {"13C_WeaponG3SG1", 4},
            {"14C_WeaponSCAR20", 4},
            {"13C_WeaponSSG08", 4},
            {"12C_WeaponM249", 4},
            {"13C_WeaponNegev", 4},
            {"11C_HEGrenade", 5},
            {"11C_Flashbang", 5},
            {"14C_SmokeGrenade", 5},
            {"16C_MolotovGrenade", 5},
            {"19C_IncendiaryGrenade", 5},
            {"14C_DecoyGrenade", 5},
            {"4C_C4", 5},
            {"13C_WeaponTaser", 5},
            {"17C_Item_Healthshot", 5},
            {"7C_Knife", 5}
				};
				for ( const auto& [ type, value ] : classes ) if ( name == type ) { group = int( value ); break; }
				std::unique_lock lock( mutex );
				if ( types.size( ) < 2048 ) types.emplace( table, group );
		}
		if ( group < 0 ) return {};
		return unsigned( group );
	}

	inline std::optional<unsigned> runtime_dropped_chams_group( std::uintptr_t entity, const memory::module& client )
	{
		const auto group = runtime_chams_group( entity, client );
		if ( !group ) return {};
		const auto owner = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_hOwnerEntity" ) );
		const auto scene = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_pGameSceneNode" ) );
		const auto parent = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_pParent" ) );
		const auto dormant = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_bDormant" ) );
		if ( !owner || !scene || !parent || !dormant ) return {};
		const auto handle = memory::safe_read<std::uint32_t>( entity + *owner );
		const auto node = memory::safe_read<std::uintptr_t>( entity + *scene ).value_or( 0 );
		if ( !handle || ( *handle && *handle != 0xffffffff ) || !node ) return {};
		const auto parent_node = memory::safe_read<std::uintptr_t>( node + *parent );
		const auto sleeping = memory::safe_read<bool>( node + *dormant );
		return parent_node && !*parent_node && sleeping && !*sleeping ? group : std::nullopt;
	}
} // namespace features::esp::item
