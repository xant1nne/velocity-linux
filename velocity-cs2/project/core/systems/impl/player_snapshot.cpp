#include <core/systems/player_discovery.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <memory>
namespace velocity::game {
	namespace {
		template<class T> std::optional<T> field( std::uintptr_t object, unsigned offset ) { return object && object <= UINTPTR_MAX - offset ? memory::safe_read<T>( object + offset ) : std::nullopt; }
		bool finite( const math::vector3& v ) { return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) && v.length_sqr( ) < 1e12f; }
	}
	std::optional<player_frame> read_player_frame( const entity_view& entities, const entity_record& controller, const player_esp_layout& layout, player_frame_detail detail )
	{
		if ( !entities.valid( ) || !layout.controller_vtable || !layout.pawn_vtable || memory::safe_read<std::uintptr_t>( controller.object ) != layout.controller_vtable ) return {};
		const auto handle = field<std::uint32_t>( controller.object, layout.pawn_handle );
		const auto pawn = handle ? entities.by_handle( *handle ) : std::nullopt;
		if ( !pawn || memory::safe_read<std::uintptr_t>( pawn->object ) != layout.pawn_vtable ) return {};
		const auto hp = field<int>( pawn->object, layout.health );
		const auto life = field<std::uint8_t>( pawn->object, layout.life ), team = field<std::uint8_t>( pawn->object, layout.team );
		if ( !hp || !life || !team || *hp <= 0 || *hp > 10000 || *life != 0 || *team < 2 || *team > 3 ) return {};
		const auto node = field<std::uintptr_t>( pawn->object, layout.scene ).value_or( 0 ), collision = field<std::uintptr_t>( pawn->object, layout.collision ).value_or( 0 );
		const auto origin = field<math::vector3>( node, layout.origin ), mins = field<math::vector3>( collision, layout.mins ), maxs = field<math::vector3>( collision, layout.maxs );
		if ( !origin || !mins || !maxs || !finite( *origin ) || !finite( *mins ) || !finite( *maxs ) || mins->x >= maxs->x || mins->y >= maxs->y || mins->z >= maxs->z ) return {};
		player_frame result;
		result.controller = controller.handle; result.pawn = *handle; result.health = *hp; result.team = *team;
		result.origin = *origin; result.mins = *mins; result.maxs = *maxs;
		result.armor = std::clamp( field<int>( pawn->object, layout.armor ).value_or( 0 ), 0, 10000 );

		if ( detail == player_frame_detail::full )
		{
			// Cache slow-changing player metadata (name, money, ping, weapon string) for
			// 100ms per slot so 240Hz ESP does not repeat string/pointer syscalls every frame.
			struct cached_player_meta {
				std::uint32_t controller_handle{ 0xffffffffu };
				std::uintptr_t controller_obj{ 0 };
				std::uint32_t pawn_handle{ 0xffffffffu };
				std::uint32_t weapon_handle{ 0xffffffffu };
				std::uintptr_t weapon_vdata{ 0 };
				std::chrono::steady_clock::time_point expires{ };
				std::string name;
				int money{ 0 }, ping{ 0 };
				std::string weapon_name;
				int max_ammo{ -1 };
			};
			static thread_local auto meta_cache_ptr = std::make_unique<std::array<cached_player_meta, 64>>( );
			auto& meta = ( *meta_cache_ptr )[ controller.handle & 63u ];
			const auto now = std::chrono::steady_clock::now( );
			const bool meta_fresh = meta.controller_handle == controller.handle &&
				meta.controller_obj == controller.object && meta.pawn_handle == *handle && now < meta.expires;
			if ( meta_fresh )
			{
				result.name = meta.name;
				result.money = meta.money;
				result.ping = meta.ping;
			}
			else
			{
				const auto name = field<std::uintptr_t>( controller.object, layout.name ).value_or( 0 );
				result.name = name ? memory::read_string( name, 127 ) : std::string{};
				for ( auto& ch : result.name ) if ( static_cast<unsigned char>( ch ) < 128 ) ch = char( std::tolower( static_cast<unsigned char>( ch ) ) );
				const auto money = field<std::uintptr_t>( controller.object, layout.money_services ).value_or( 0 );
				result.money = std::clamp( field<int>( money, layout.money ).value_or( 0 ), 0, 10000000 );
				result.ping = std::clamp( field<int>( controller.object, layout.ping ).value_or( 0 ), 0, 10000 );
				meta.controller_handle = controller.handle;
				meta.controller_obj = controller.object;
				meta.pawn_handle = *handle;
				meta.name = result.name;
				meta.money = result.money;
				meta.ping = result.ping;
				meta.expires = now + std::chrono::milliseconds( 100 );
			}
			const auto items = field<std::uintptr_t>( pawn->object, layout.item_services ).value_or( 0 );
			result.helmet = field<std::uint8_t>( items, layout.helmet ) == 1; result.defuser = field<std::uint8_t>( items, layout.defuser ) == 1;
			result.scoped = field<std::uint8_t>( pawn->object, layout.scoped ) == 1; result.defusing = field<std::uint8_t>( pawn->object, layout.defusing ) == 1;
			const auto flash = field<float>( pawn->object, layout.flash ); result.flashed = flash && std::isfinite( *flash ) && *flash > 0;
			const auto& bones = layout.bones;
			const auto cache = field<std::uintptr_t>( node, bones.cache ).value_or( 0 );
			const auto count = field<std::uint16_t>( node, bones.count ).value_or( 0 );
			if ( cache && count >= result.bones.size( ) && count <= 1024 && bones.stride >= 12 && bones.stride <= 64 && bones.position <= bones.stride - 12 )
			{
				std::array<std::byte, 27 * 64> data;
				if ( memory::copy_read( cache, data.data( ), result.bones.size( ) * bones.stride ) && field<std::uintptr_t>( node, bones.cache ) == cache && field<std::uint16_t>( node, bones.count ) == count )
					for ( unsigned i = 0; i < result.bones.size( ); ++i )
					{
						math::vector3 position{}; std::memcpy( &position, data.data( ) + i * bones.stride + bones.position, sizeof( position ) );
						if ( finite( position ) && ( position - result.origin ).length_sqr( ) < 1000000 ) result.bones[ i ].position = position;
					}
			}
			const auto services = field<std::uintptr_t>( pawn->object, layout.weapon_services ).value_or( 0 );
			const auto active = field<std::uint32_t>( services, layout.active_weapon );
			const auto weapon = active ? entities.by_handle( *active ) : std::nullopt;
			if ( weapon )
			{
				const auto data = field<std::uintptr_t>( weapon->object, layout.vdata ).value_or( 0 );
				if ( meta_fresh && meta.weapon_handle == *active && meta.weapon_vdata == data && !meta.weapon_name.empty( ) )
				{
					result.weapon.name = meta.weapon_name;
					result.weapon.max_ammo = meta.max_ammo;
					result.weapon.ammo = field<int>( weapon->object, layout.clip ).value_or( -1 );
					result.weapon.handle = *active;
				}
				else
				{
					const auto label = field<std::uintptr_t>( data, layout.weapon_name ).value_or( 0 );
					if ( label )
					{
						result.weapon.name = memory::read_string( label, 64 );
						if ( result.weapon.name.starts_with( "weapon_" ) ) result.weapon.name.erase( 0, 7 );
						result.weapon.ammo = field<int>( weapon->object, layout.clip ).value_or( -1 ); result.weapon.max_ammo = field<int>( data, layout.max_clip ).value_or( -1 );
						result.weapon.handle = *active;
						const auto current = entities.by_handle( *active );
						if ( !current || current->object != weapon->object || field<std::uint32_t>( services, layout.active_weapon ) != active || field<std::uintptr_t>( weapon->object, layout.vdata ) != data ) result.weapon = {};
						else
						{
							meta.weapon_handle = *active;
							meta.weapon_vdata = data;
							meta.weapon_name = result.weapon.name;
							meta.max_ammo = result.weapon.max_ammo;
						}
					}
				}
			}
		}

		const auto current = entities.by_handle( controller.handle ), current_pawn = entities.by_handle( *handle );
		if ( !current || current->object != controller.object || !current_pawn || current_pawn->object != pawn->object || field<std::uint32_t>( controller.object, layout.pawn_handle ) != handle || field<std::uintptr_t>( pawn->object, layout.scene ) != node || field<std::uintptr_t>( pawn->object, layout.collision ) != collision || field<int>( pawn->object, layout.health ) != hp || field<std::uint8_t>( pawn->object, layout.life ) != 0 ) return {};
		return result;
	}
}
