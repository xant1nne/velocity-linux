
// ================================================================================
// Все обновления тут:
// Бот: https://t.me/imguisource_bot
// Канал: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй: https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/entity_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>

namespace velocity::game {
	namespace {
		constexpr std::string_view handle_pattern = "83 fe fd 77 ? 48 89 f0 48 c1 e8 ? 83 e0 ? 48 8b 54 c7 ? 48 85 d2 74 ? 89 f0 25 ? ? ? ? 48 6b c0 ? 48 01 d0 31 d2 3b 70 ? 75 ? 48 8b 10 48 89 d0 c3";
		constexpr std::string_view index_pattern = "31 c0 81 fe ? ? ? ? 77 ? 89 f0 c1 f8 ? 48 98 48 8b 44 c7 ? 48 85 c0 74 ? 89 f2 81 e2 ? ? ? ? 48 6b d2 ? 48 01 c2 31 c0 0f b7 4a ? 81 e1 ? ? ? ? 39 f1 74 ? c3 0f 1f 44 00 00 48 8b 02 c3";
		std::uint32_t word( std::span<const std::byte> bytes, std::size_t offset )
		{
			std::uint32_t value{};
			std::memcpy( &value, bytes.data( ) + offset, 4 );
			return value;
		}
		std::uint8_t byte( std::span<const std::byte> bytes, std::size_t offset ) { return std::to_integer<std::uint8_t>( bytes[ offset ] ); }
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code = false, bool write = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && ( !code || segment.executable ) && ( !write || segment.writable ) && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		std::optional<std::uint32_t> method_slot( const memory::module& module, std::uintptr_t table, std::uintptr_t method )
		{
			std::optional<std::uint32_t> result;
			for ( unsigned i = 0; i < 1024; ++i )
			{
				if ( table > std::numeric_limits<std::uintptr_t>::max( ) - i * sizeof( std::uintptr_t ) ) return {};
				const auto slot = table + i * sizeof( std::uintptr_t );
				if ( !contains( module, slot, sizeof( std::uintptr_t ) ) ) return {};
				const auto target = memory::safe_read<std::uintptr_t>( slot ).value_or( 0 );
				if ( !contains( module, target, 1, true ) ) return result;
				if ( target != method ) continue;
				if ( result ) return {};
				result = i;
			}
			return {};
		}
		std::uintptr_t nearby( const memory::module& module, std::uintptr_t start, std::size_t length, std::string_view pattern )
		{
			if ( length > std::numeric_limits<std::uintptr_t>::max( ) - start ) return 0;
			auto region = module;
			for ( auto& segment : region.segments ) { segment.begin = std::max( segment.begin, start ); segment.end = std::min( segment.end, start + length ); }
			return memory::resolve_in_module( region, pattern );
		}
		std::optional<player_layout> discover_player_layout( const memory::module& module )
		{
			player_layout result;
			result.controller_vtable = memory::find_vtable_by_rtti( module.base, "CCSPlayerController" );
			result.pawn_vtable = memory::find_vtable_by_rtti( module.base, "C_CSPlayerPawn" );
			if ( !result.controller_vtable || !result.pawn_vtable ) return {};
			struct request { const char* owner; const char* name; std::uint32_t player_layout::* member; std::uint32_t width; };
			constexpr request required[]{
				{ "CBasePlayerController", "m_bIsLocalPlayerController", &player_layout::local, 1 },
				{ "CCSPlayerController", "m_hPlayerPawn", &player_layout::pawn_handle, 4 },
				{ "C_BaseEntity", "m_iHealth", &player_layout::health, 4 },
				{ "C_BaseEntity", "m_lifeState", &player_layout::life_state, 1 },
				{ "C_BaseEntity", "m_iTeamNum", &player_layout::team, 1 },
				{ "C_BaseEntity", "m_vecAbsVelocity", &player_layout::velocity, sizeof( math::vector3 ) },
				{ "C_CSPlayerPawn", "m_bIsScoped", &player_layout::scoped, 1 },
				{ "CCSPlayerController", "m_hObserverPawn", &player_layout::observer_pawn, 4 },
				{ "C_BasePlayerPawn", "m_pObserverServices", &player_layout::observer_services, 8 },
				{ "CPlayer_ObserverServices", "m_hObserverTarget", &player_layout::observer_target, 4 },
				{ "C_BasePlayerPawn", "m_hController", &player_layout::pawn_controller, 4 }
			};
			std::map<std::string_view, systems::schema_class> classes;
			const auto owner = [ & ]( std::string_view name ) -> const systems::schema_class* {
				auto found = classes.find( name );
				if ( found != classes.end( ) ) return &found->second;
				auto type = systems::discover_schema_class( module, name );
				return type ? &classes.emplace( name, std::move( *type ) ).first->second : nullptr;
			};
			const auto field = [ & ]( const char* name, const char* member, std::uint32_t width ) -> std::optional<std::uint32_t> {
				const auto type = owner( name );
				if ( !type || type->size < width ) return {};
				const auto found = type->fields.find( fnv1a::runtime_hash( member ) );
				return found != type->fields.end( ) && found->second <= type->size - width ? std::optional{ found->second } : std::nullopt;
			};
			for ( const auto& request : required )
			{
				const auto offset = field( request.owner, request.name, request.width );
				if ( !offset ) return {};
				result.*request.member = *offset;
			}
			const auto nested = owner( "EntitySpottedState_t" );
			const auto state = nested ? field( "C_CSPlayerPawn", "m_entitySpottedState", nested->size ) : std::nullopt;
			const auto spotted = field( "EntitySpottedState_t", "m_bSpotted", 1 );
			if ( !state || !spotted || *state > std::numeric_limits<std::uint32_t>::max( ) - *spotted ) return {};
			result.spotted = *state + *spotted;
			return result;
		}
	}
	bool valid_entity_layout( const entity_layout& layout )
	{
		if ( layout.chunk_shift < 1 || layout.chunk_shift > 10 || layout.chunks_count < 1 || layout.chunks_count > 64 || layout.chunks_offset < sizeof( std::uintptr_t ) || layout.chunks_offset > 0x100000 || layout.chunks_offset % alignof( std::uintptr_t ) ) return false;
		if ( layout.index_mask < 1 || layout.index_mask > 0xffff || ( layout.index_mask & ( layout.index_mask + 1 ) ) || layout.index_mask + 1 != layout.chunks_count * ( 1u << layout.chunk_shift ) || layout.maximum_index != layout.index_mask - 1 ) return false;
		return layout.entry_size >= 16 && layout.entry_size <= 512 && layout.entry_size % alignof( std::uintptr_t ) == 0 && layout.handle_offset >= sizeof( std::uintptr_t ) && layout.handle_offset <= layout.entry_size - 4 && layout.handle_offset % alignof( std::uint32_t ) == 0;
	}
	std::optional<entity_layout> decode_entity_layout( std::span<const std::byte> handle, std::span<const std::byte> index )
	{
		if ( handle.size( ) != 53 || index.size( ) != 68 || memory::resolve_in_bytes( handle, handle_pattern, 1 ) != 1 || memory::resolve_in_bytes( index, index_pattern, 1 ) != 1 ) return {};
		entity_layout layout{ byte( handle, 19 ), std::uint32_t( byte( handle, 14 ) ) + 1, byte( handle, 11 ), word( index, 50 ), byte( handle, 35 ), byte( handle, 43 ), word( index, 4 ) };
		// These operand forms sign-extend disp8/imm8. Reject unsupported negative values.
		if ( byte( handle, 14 ) >= 128 || layout.chunks_offset >= 128 || layout.entry_size >= 128 || layout.handle_offset >= 128 ) return {};
		if ( !valid_entity_layout( layout ) || layout.chunk_shift != byte( index, 14 ) || layout.chunks_offset != byte( index, 21 ) || layout.entry_size != byte( index, 38 ) || layout.handle_offset != byte( index, 47 ) ) return {};
		const auto slot_mask = ( 1u << layout.chunk_shift ) - 1;
		if ( word( handle, 28 ) != slot_mask || word( index, 31 ) != slot_mask ) return {};
		return layout;
	}
	std::optional<entity_bindings> discover_entity_bindings( const memory::module& module )
	{
		const auto reject = []( const char* reason ) -> std::optional<entity_bindings> { std::fprintf( stderr, "[velocity] native entity discovery rejected: %s\n", reason ); return {}; };
		const auto handle = memory::resolve_in_module( module, handle_pattern ), index = memory::resolve_in_module( module, index_pattern );
		std::array<std::byte, 53> handle_code;
		std::array<std::byte, 68> index_code;
		if ( !handle || !index || !memory::copy_read( handle, handle_code.data( ), handle_code.size( ) ) || !memory::copy_read( index, index_code.data( ), index_code.size( ) ) ) return reject( "lookup code missing or ambiguous" );
		const auto layout = decode_entity_layout( handle_code, index_code );
		if ( !layout ) return reject( "index/handle lookup layouts disagree or are unsupported" );
		entity_bindings binding;
		binding.base = module.base;
		binding.identities = *layout;
		binding.system_vtable = memory::find_vtable_by_rtti( module.base, "CGameEntitySystem" );
		binding.storage = memory::resolve_in_module( module, "45 0f b6 c0 48 89 3d * ? ? ? ? e9 ? ? ? ?" );
		if ( !binding.system_vtable || !contains( module, binding.storage, sizeof( std::uintptr_t ), false, true ) || binding.storage % alignof( std::uintptr_t ) ) return reject( "entity-system RTTI/storage invalid" );
		// The publisher is a free initialization thunk, not a virtual method.
		const auto initialize = memory::resolve_in_module( module, "45 0f b6 c0 48 89 3d ? ? ? ? > e9 ? ? ? ?" );
		if ( !initialize || !contains( module, initialize, 1, true ) ) return reject( "storage publisher tail target invalid" );
		const auto player = discover_player_layout( module );
		if ( !player ) return reject( "player schema/RTTI invalid" );
		binding.player = *player;
		binding.add = memory::resolve_in_module( module, "55 48 89 e5 41 56 49 89 fe 41 55 41 54 49 89 f4 53 83 fa ff" );
		binding.remove = memory::resolve_in_module( module, "55 48 89 e5 41 56 41 55 49 89 fd 41 54 49 89 f4 53 83 fa ff" );
		if ( !binding.add || !binding.remove || !nearby( module, binding.add, 0x400, "48 8b 3c 18 48 83 eb 08 48 8b 07 ff 10" ) || !nearby( module, binding.remove, 0x400, "4c 89 e6 48 8b 3c 18 48 83 eb 08 48 8b 07 ff 50 10" ) ) return reject( "lifecycle callback/listener ABI not verified" );
		const auto add = method_slot( module, binding.system_vtable, binding.add ), remove = method_slot( module, binding.system_vtable, binding.remove );
		if ( !add || !remove || *add == *remove ) return reject( "lifecycle virtual slots missing or ambiguous" );
		binding.add_slot = *add;
		binding.remove_slot = *remove;
		return binding;
	}
}
