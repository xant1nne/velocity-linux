
// ================================================================================
// Release channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Second channel: t.me/il2cpp_src (shit src 🧨)
// Telegram bot: t.me/imguisource_bot
// ================================================================================

#include <core/systems/schemas.hpp>
#include <core/features/misc/scope.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
namespace velocity::game {
	namespace {
		template <class T> std::optional<T> field( std::uintptr_t p, std::uint32_t off )
		{
			return p && off ? memory::safe_read<T>( p + off ) : std::nullopt;
		}
		bool finite( math::vector3 v )
		{
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) && v.length_sqr( ) < 1e10f;
		}
		bool valid( const scope_frame& f )
		{
			if ( !finite( f.velocity ) || !std::isfinite( f.fov ) || f.fov <= 1 || f.fov >= 179 )
			{
				return false;
			}
			for ( float v :
				  { f.accuracy_penalty, f.turning_inaccuracy, f.inaccuracy_move, f.jump_initial, f.jump_apex } )
			{
				if ( !std::isfinite( v ) || v < 0 || v > 100 )
				{
					return false;
				}
			}
			return std::isfinite( f.max_speed ) && f.max_speed >= 0 && f.max_speed <= 100000 &&
				   std::isfinite( f.jump_impulse ) && std::abs( f.jump_impulse ) <= 100000;
		}
	} // namespace
	std::optional<scope_frame> read_scope( const entity_view& entities, const local_player& local, std::uintptr_t base,
										   float fov, std::optional<float> jump_impulse )
	{
		if ( !base || !local.alive( ) || !entities.valid( ) )
		{
			return { };
		}
		const auto pawn = entities.by_handle( local.pawn_handle ),
				   owner = entities.by_handle( local.controller_handle );
		if ( !pawn || !owner ||
			 memory::safe_read<std::uintptr_t>( pawn->object ).value_or( 0 ) !=
				 base + linux_runtime_data::pawn_vtable_rva ||
			 memory::safe_read<std::uintptr_t>( owner->object ).value_or( 0 ) !=
				 base + linux_runtime_data::controller_vtable_rva ||
			 field<std::uint32_t>( owner->object, linux_runtime_data::pawn_handle_offset ) != local.pawn_handle )
		{
			return { };
		}
		constexpr auto services_offset = systems::schemas::lookup( "C_BasePlayerPawn", "m_pWeaponServices" ),
					   handle_offset = systems::schemas::lookup( "CPlayer_WeaponServices", "m_hActiveWeapon" ),
					   data_offset = systems::schemas::lookup( "C_BaseEntity", "m_nSubclassID" ) + 8;
		static_assert( services_offset && handle_offset && data_offset > 8 );
		const auto services = field<std::uintptr_t>( pawn->object, services_offset ).value_or( 0 );
		const auto handle = field<std::uint32_t>( services, handle_offset ).value_or( 0 );
		const auto weapon = entities.by_handle( handle );
		if ( !weapon || !handle )
		{
			return { };
		}
		const auto table = memory::safe_read<std::uintptr_t>( weapon->object ).value_or( 0 );
		const auto& known = linux_visual_data::item_bindings;
		const auto binding = std::lower_bound( known.begin( ), known.end( ), table - base,
											   []( const auto& a, std::uintptr_t v ) { return a.vtable_rva < v; } );
		if ( table < base || binding == known.end( ) || binding->vtable_rva != table - base )
		{
			return { };
		}
		const auto data = field<std::uintptr_t>( weapon->object, data_offset ).value_or( 0 );
		if ( !data )
		{
			return { };
		}
		const auto mode = field<int>( weapon->object, systems::schemas::lookup( "C_CSWeaponBase", "m_weaponMode" ) );
		const auto velocity =
			field<math::vector3>( pawn->object, systems::schemas::lookup( "C_BaseEntity", "m_vecAbsVelocity" ) );
		const auto flags = field<std::uint32_t>( pawn->object, systems::schemas::lookup( "C_BaseEntity", "m_fFlags" ) );
		const auto walk =
			field<std::uint8_t>( pawn->object, systems::schemas::lookup( "C_CSPlayerPawn", "m_bIsWalking" ) );
		const auto penalty = field<float>( weapon->object,
										   systems::schemas::lookup( "C_CSWeaponBase", "m_fAccuracyPenalty" ) ),
				   turn = field<float>( weapon->object,
										systems::schemas::lookup( "C_CSWeaponBase", "m_flTurningInaccuracy" ) );
		const auto speeds = field<std::array<float, 2>>(
					   data, systems::schemas::lookup( "CCSWeaponBaseVData", "m_flMaxSpeed" ) ),
				   moves = field<std::array<float, 2>>(
					   data, systems::schemas::lookup( "CCSWeaponBaseVData", "m_flInaccuracyMove" ) );
		const auto initial = field<float>(
					   data, systems::schemas::lookup( "CCSWeaponBaseVData", "m_flInaccuracyJumpInitial" ) ),
				   apex =
					   field<float>( data, systems::schemas::lookup( "CCSWeaponBaseVData", "m_flInaccuracyJumpApex" ) );
		if ( !mode || *mode < 0 || *mode > 1 || !velocity || !flags || !walk || *walk > 1 || !penalty || !turn ||
			 !speeds || !moves || !initial || !apex || ( !( *flags & 1 ) && !jump_impulse ) )
		{
			return { };
		}
		scope_frame result{ local.pawn_handle,
							handle,
							*velocity,
							bool( *walk ),
							bool( *flags & 1 ),
							*penalty,
							*turn,
							( *speeds )[ *mode ],
							( *moves )[ *mode ],
							*initial,
							*apex,
							jump_impulse.value_or( 0 ),
							fov };
		if ( !valid( result ) )
		{
			return { };
		}
		const auto still_pawn = entities.by_handle( local.pawn_handle ),
				   still_owner = entities.by_handle( local.controller_handle ),
				   still_weapon = entities.by_handle( handle );
		if ( !still_pawn || !still_owner || !still_weapon || still_pawn->object != pawn->object ||
			 still_owner->object != owner->object || still_weapon->object != weapon->object ||
			 field<std::uint32_t>( owner->object, linux_runtime_data::pawn_handle_offset ) != local.pawn_handle ||
			 field<std::uintptr_t>( pawn->object, services_offset ) != services ||
			 field<std::uint32_t>( services, handle_offset ) != handle ||
			 field<std::uintptr_t>( weapon->object, data_offset ) != data )
		{
			return { };
		}
		return result;
	}
	std::optional<scope_frame> read_scope_runtime( const entity_view& entities, const local_player& local, float fov, std::optional<float> jump_impulse )
	{
		const auto* layout=current_player_bindings();
		if(!layout || !local.alive() || !entities.valid()) return {};
		const auto pawn=entities.by_handle(local.pawn_handle), owner=entities.by_handle(local.controller_handle);
		if(!pawn || !owner || memory::safe_read<std::uintptr_t>(pawn->object)!=layout->pawn_vtable || memory::safe_read<std::uintptr_t>(owner->object)!=layout->controller_vtable || field<std::uint32_t>(owner->object,layout->pawn_handle)!=local.pawn_handle) return {};
		const auto schema=[](const char* owner,const char* name) {return systems::schemas::try_lookup(owner,fnv1a::runtime_hash(name));};
		const auto velocity_offset=schema("C_BaseEntity","m_vecAbsVelocity"), flags=schema("C_BaseEntity","m_fFlags"), walk=schema("C_CSPlayerPawn","m_bIsWalking"), mode=schema("C_CSWeaponBase","m_weaponMode"), penalty=schema("C_CSWeaponBase","m_fAccuracyPenalty"), turn=schema("C_CSWeaponBase","m_flTurningInaccuracy"), speed=schema("CCSWeaponBaseVData","m_flMaxSpeed"), move=schema("CCSWeaponBaseVData","m_flInaccuracyMove"), initial=schema("CCSWeaponBaseVData","m_flInaccuracyJumpInitial"), apex=schema("CCSWeaponBaseVData","m_flInaccuracyJumpApex"), owner_offset=schema("C_BaseEntity","m_hOwnerEntity");
		if(!velocity_offset || !flags || !walk || !mode || !penalty || !turn || !speed || !move || !initial || !apex || !owner_offset) return {};
		const auto services=field<std::uintptr_t>(pawn->object,layout->weapon_services).value_or(0);
		const auto handle=field<std::uint32_t>(services,layout->active_weapon).value_or(0); const auto weapon=entities.by_handle(handle);
		if(!weapon || field<std::uint32_t>(weapon->object,*owner_offset)!=local.pawn_handle) return {};
		const auto data=field<std::uintptr_t>(weapon->object,layout->vdata).value_or(0); if(!data) return {};
		const auto selected=field<int>(weapon->object,*mode); const auto velocity=field<math::vector3>(pawn->object,*velocity_offset);
		const auto ground=field<std::uint32_t>(pawn->object,*flags); const auto walking=field<std::uint8_t>(pawn->object,*walk);
		const auto p=field<float>(weapon->object,*penalty), t=field<float>(weapon->object,*turn);
		const auto speeds=field<std::array<float,2>>(data,*speed), moves=field<std::array<float,2>>(data,*move);
		const auto j0=field<float>(data,*initial), j1=field<float>(data,*apex);
		if(!selected || *selected<0 || *selected>1 || !velocity || !ground || !walking || *walking>1 || !p || !t || !speeds || !moves || !j0 || !j1 || (!(*ground&1) && !jump_impulse)) return {};
		scope_frame result{local.pawn_handle,handle,*velocity,bool(*walking),bool(*ground&1),*p,*t,(*speeds)[*selected],(*moves)[*selected],*j0,*j1,jump_impulse.value_or(0),fov};
		const auto current=entities.by_handle(handle);
		if(!valid(result) || !current || current->object!=weapon->object || current->identity!=weapon->identity || field<std::uint32_t>(services,layout->active_weapon)!=handle || field<std::uintptr_t>(weapon->object,layout->vdata)!=data) return {};
		return result;
	}

	std::optional<float> scope_spread_pixels( const scope_frame& f, float height )
	{
		if ( !valid( f ) || !std::isfinite( height ) || height <= 0 || height > 16384 )
		{
			return { };
		}
		const auto speed = f.velocity.length_2d( );
		const auto edge0 = f.max_speed * .34f, edge1 = f.max_speed * .95f;
		auto factor = edge0 == edge1 ? ( speed >= edge1 ? 1.f : 0.f )
									 : std::clamp( ( speed - edge0 ) / ( edge1 - edge0 ), 0.f, 1.f );
		float move = 0, air = 0;
		if ( factor > 0 )
		{
			if ( !f.walking )
			{
				factor = std::pow( factor, .25f );
			}
			move = factor * f.inaccuracy_move;
		}
		if ( !f.on_ground )
		{
			const auto threshold = std::sqrt( std::abs( f.jump_impulse ) ),
					   vertical = std::sqrt( std::abs( f.velocity.z ) ), lo = threshold * .25f;
			air = lo == threshold
					  ? ( vertical >= threshold ? f.jump_initial : f.jump_apex )
					  : f.jump_apex + ( vertical - lo ) / ( threshold - lo ) * ( f.jump_initial - f.jump_apex );
			air = std::clamp( air, 0.f, f.jump_initial * 2 );
		}
		const auto inaccuracy = std::fmin( 1.f, f.turning_inaccuracy + move + air + f.accuracy_penalty );
		const auto pixels =
			inaccuracy * 320.f / std::tan( f.fov * std::numbers::pi_v<float> / 360.f ) * ( height / 480.f );
		return std::isfinite( pixels ) ? std::optional<float>{ pixels } : std::nullopt;
	}
} // namespace velocity::game
