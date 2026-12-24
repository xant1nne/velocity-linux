
// ================================================================================
// Наш телеграм бот: t.me/imguisource_bot
// Наш канал ImGui Source: t.me/ImGui_Source_FIXNEY
// Второй канал shit src 🧨: t.me/il2cpp_src
// ================================================================================

#include <core/systems/weapon_data.hpp>
#include <core/systems/schemas.hpp>
#include <algorithm>
#include <array>
#include <map>
#include <limits>

namespace velocity::game {
	namespace {
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) {
				return segment.readable && ( !code || segment.executable ) && address >= segment.begin && address < segment.end && size <= segment.end - address;
			} );
		}
	}
	std::optional<vdata_accessor> decode_vdata_accessor( std::span<const std::byte> code )
	{
		// mov rax,[rdi+pointer]; mov eax,[rax+member]; ret. No native call is made.
		if ( code.size( ) != 14 || memory::resolve_in_bytes( code, "48 8b 87 ? ? ? ? 8b 80 ? ? ? ? c3", 1 ) != 1 ) return {};
		vdata_accessor result;
		std::memcpy( &result.pointer, code.data( ) + 3, 4 );
		std::memcpy( &result.member, code.data( ) + 9, 4 );
		return result;
	}
	std::optional<std::uint32_t> resolve_vdata_offset( const memory::module& module, std::uintptr_t table, std::span<const std::uint32_t> members, std::uint32_t entity_size )
	{
		if ( !table || members.size( ) < 2 || entity_size < sizeof( std::uintptr_t ) ) return {};
		std::map<std::uint32_t, std::optional<std::uint32_t>> matches;
		for ( const auto member : members ) if ( !matches.emplace( member, std::nullopt ).second ) return {};
		bool terminated = false;
		for ( unsigned slot = 0; slot < 1024; ++slot )
		{
			if ( table > std::numeric_limits<std::uintptr_t>::max( ) - slot * sizeof( std::uintptr_t ) ) return {};
			const auto entry = table + slot * sizeof( std::uintptr_t );
			if ( !contains( module, entry, sizeof( std::uintptr_t ) ) ) return {};
			const auto target = memory::safe_read<std::uintptr_t>( entry ).value_or( 0 );
			if ( !contains( module, target, 1, true ) ) { terminated = true; break; }
			if ( !contains( module, target, 14, true ) ) continue;
			std::array<std::byte, 14> code;
			if ( !memory::copy_read( target, code.data( ), code.size( ) ) ) return {};
			const auto accessor = decode_vdata_accessor( code );
			if ( !accessor ) continue;
			const auto found = matches.find( accessor->member );
			if ( found == matches.end( ) ) continue;
			if ( accessor->pointer < sizeof( std::uintptr_t ) || accessor->pointer % alignof( std::uintptr_t ) || accessor->pointer > entity_size - sizeof( std::uintptr_t ) ) return {};
			if ( found->second && *found->second != accessor->pointer ) return {};
			found->second = accessor->pointer;
		}
		if ( !terminated ) return {};
		std::optional<std::uint32_t> result;
		for ( const auto& [ member, pointer ] : matches )
		{
			if ( !pointer || ( result && *result != *pointer ) ) return {};
			result = pointer;
		}
		return result;
	}
	std::optional<std::uint32_t> discover_weapon_vdata_offset( const memory::module& module )
	{
		const auto entity = systems::discover_schema_class( module, "C_BaseEntity" );
		const auto data = systems::discover_schema_class( module, "CCSWeaponBaseVData" );
		if ( !entity || !data ) return {};
		constexpr std::array names{ "m_WeaponType", "m_GearSlot", "m_GearSlotPosition", "m_nPrice" };
		std::array<std::uint32_t, names.size( )> members;
		for ( std::size_t i = 0; i < names.size( ); ++i )
		{
			const auto field = data->fields.find( fnv1a::runtime_hash( names[ i ] ) );
			if ( field == data->fields.end( ) || data->size < 4 || field->second > data->size - 4 ) return {};
			members[ i ] = field->second;
		}
		const auto weapon = resolve_vdata_offset( module, memory::find_vtable_by_rtti( module.base, "C_CSWeaponBase" ), members, entity->size );
		const auto grenade = resolve_vdata_offset( module, memory::find_vtable_by_rtti( module.base, "C_BaseCSGrenade" ), members, entity->size );
		return weapon && grenade && *weapon == *grenade ? weapon : std::nullopt;
	}
}
