
// ================================================================================
// Телеграм экосистема:
// - Бот: t.me/imguisource_bot
// - Канал 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// - Канал 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/prediction.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/memory/memory.hpp>
#include <cmath>
#include <array>
#include <mutex>
#include <chrono>
#include <utilities/fnv1a.hpp>
#include <utilities/debug_log.hpp>

namespace systems {
	namespace {
		std::optional<prediction::hulls> discover_movement_hulls( const memory::module& module )
		{
			const auto table = memory::find_vtable_by_rtti( module.base, "C_CSGameRules" );
			if ( !table ) return { };
			const auto contains = [ & ]( std::uintptr_t address, std::size_t size, bool code ) {
				return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && segment.executable == code && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
			};
			const auto valid = []( const prediction::hull& value ) {
				return std::isfinite( value.mins.x ) && std::isfinite( value.mins.y ) && std::isfinite( value.maxs.x ) && std::isfinite( value.maxs.y ) && std::isfinite( value.maxs.z ) && value.mins.z == 0.f && value.mins.x < 0.f && value.mins.y < 0.f && value.mins.x == -value.maxs.x && value.mins.y == -value.maxs.y && value.maxs.x <= 64.f && value.maxs.y <= 64.f && value.maxs.z > 0.f && value.maxs.z <= 128.f;
			};
			std::optional<prediction::hulls> result;
			for ( unsigned slot = 0; slot < 1024; ++slot )
			{
				if ( !contains( table + slot * 8, 8, false ) ) break;
				const auto method = memory::safe_read<std::uintptr_t>( table + slot * 8 ).value_or( 0 );
				if ( !contains( method, 8, true ) ) break;
				const auto code = memory::safe_read<std::array<unsigned char, 8>>( method );
				if ( !code || ( *code )[ 0 ] != 0x48 || ( *code )[ 1 ] != 0x8d || ( *code )[ 2 ] != 0x05 || ( *code )[ 7 ] != 0xc3 ) continue;
				std::int32_t displacement{ };
				std::memcpy( &displacement, code->data( ) + 3, 4 );
				const auto address = std::uintptr_t( std::int64_t( method + 7 ) + displacement );
				if ( !contains( address, sizeof( math::vector3 ) * 5, false ) ) continue;
				const auto vectors = memory::safe_read<std::array<math::vector3, 5>>( address );
				if ( !vectors ) continue;
				const prediction::hulls candidate{ { ( *vectors )[ 1 ], ( *vectors )[ 2 ] }, { ( *vectors )[ 3 ], ( *vectors )[ 4 ] } };
				if ( !valid( candidate.standing ) || !valid( candidate.ducked ) || candidate.standing.maxs.z <= candidate.ducked.maxs.z || candidate.standing.mins != candidate.ducked.mins || candidate.standing.maxs.x != candidate.ducked.maxs.x || candidate.standing.maxs.y != candidate.ducked.maxs.y || !std::isfinite( ( *vectors )[ 0 ].z ) || ( *vectors )[ 0 ].z <= 0.f || ( *vectors )[ 0 ].z >= candidate.standing.maxs.z ) continue;
				if ( result ) return { };
				result = candidate;
			}

			return result;
		}
	}

	std::optional<prediction::hulls> prediction::movement_hulls( )
	{
		static thread_local std::optional<hulls> cached;
		static thread_local auto retry = std::chrono::steady_clock::time_point{ };
		if ( cached ) return cached;
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry ) return { };
		retry = now + std::chrono::seconds( 1 );
		const auto module = memory::find_module( "libclient.so" );
		if ( module ) cached = discover_movement_hulls( *module );
		if ( !cached ) velocity::debug::log( "[error] movement hull discovery failed" );

		return cached;
	}

	std::optional<prediction::state> prediction::capture_prestate(std::uintptr_t pawn, std::uintptr_t movement_services)
	{
		static std::mutex mutex; static std::optional<layout> cached; static auto next_retry=std::chrono::steady_clock::time_point{};
		if (!pawn || !movement_services) return {};
		layout fields{};
		{
			std::lock_guard lock{mutex};
			if (!cached) {
				const auto now=std::chrono::steady_clock::now();
				if (now<next_retry) return {};
				next_retry=now+std::chrono::seconds(1);
				const std::array<std::pair<const char*,const char*>,16> names{{
					{"C_BasePlayerPawn","m_pMovementServices"},{"C_BaseEntity","m_pGameSceneNode"},
					{"C_BaseEntity","m_fFlags"},{"C_BaseEntity","m_vecAbsVelocity"},{"CGameSceneNode","m_vecAbsOrigin"},
					{"C_BaseEntity","m_vecVelocity"},{"CNetworkVelocityVector","m_vecX"},{"CNetworkVelocityVector","m_vecY"},
					{"CNetworkVelocityVector","m_vecZ"},{"CPlayer_MovementServices","m_flCmdForwardMove"},
					{"CPlayer_MovementServices","m_flCmdLeftMove"},{"CPlayer_MovementServices","m_flCmdUpMove"},
					{"CPlayer_MovementServices_Humanoid","m_flSurfaceFriction"},{"CCSPlayer_MovementServices","m_flStamina"},
					{"CPlayer_MovementServices","m_vecLastMovementImpulses"},{"CPlayer_MovementServices","m_nButtons"}}};
				std::array<std::uint32_t,16> values{};
				for (std::size_t i=0;i<names.size();++i) {
					const auto value=schemas::try_lookup(names[i].first,fnv1a::runtime_hash(names[i].second));
					if (!value) { velocity::debug::log("prediction_schema_missing class=%s field=%s",names[i].first,names[i].second); return {}; }
					values[i]=*value;
				}
				cached=layout{values[0],values[1],values[2],values[3],values[4],values[5],values[6],values[7],values[8],values[9],values[10],values[11],values[12],values[13],values[14],values[15]};
				velocity::debug::log("prediction_schema_runtime fields=%zu",values.size());
			}
			fields=*cached;
		}
		return capture_prestate(pawn,movement_services,fields);
	}
	std::optional<prediction::state> prediction::capture_prestate(std::uintptr_t pawn, std::uintptr_t movement_services, const layout& offsets)
	{
		if ( !pawn || !movement_services ||
			 memory::safe_read<std::uintptr_t>( pawn + offsets.service ) !=
				 movement_services )
		{
			return { };
		}

		const auto scene =
			memory::safe_read<std::uintptr_t>( pawn + offsets.scene )
				.value_or( 0 );
		if ( !scene )
		{
			return { };
		}

		const auto flags = memory::safe_read<std::uint32_t>( pawn + offsets.flags );
		const auto velocity =
			memory::safe_read<math::vector3>( pawn + offsets.velocity );
		const auto origin =
			memory::safe_read<math::vector3>( scene + offsets.origin );
		const auto network = pawn + offsets.network;
		const auto x = memory::safe_read<float>( network + offsets.x );
		const auto y = memory::safe_read<float>( network + offsets.y );
		const auto z = memory::safe_read<float>( network + offsets.z );
		const auto forward = memory::safe_read<float>(movement_services + offsets.forward);
		const auto left = memory::safe_read<float>(movement_services + offsets.left);
		const auto up = memory::safe_read<float>(movement_services + offsets.up);
		const auto raw_impulses = offsets.impulses
			? memory::safe_read<math::vector3>(movement_services + offsets.impulses)
			: std::optional<math::vector3>{};
		const auto friction = memory::safe_read<float>(
			movement_services + offsets.friction );
		const auto stamina = memory::safe_read<float>( movement_services +
													   offsets.stamina );
		// CInButtonState begins with a vtable pointer; m_pButtonStates[0] sits right after it.
		const auto raw_buttons = offsets.buttons
			? memory::safe_read<std::uint64_t>( movement_services + offsets.buttons + sizeof( std::uintptr_t ) )
			: std::optional<std::uint64_t>{ };
		if ( !flags || !velocity || !origin || !x || !y || !z || !forward || !left || !up ||
			 ( offsets.impulses && !raw_impulses ) || ( offsets.buttons && !raw_buttons ) || !friction || !stamina )
		{
			return { };
		}

		const auto finite = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z ) &&
				   std::abs( value.x ) <= 1048576.f && std::abs( value.y ) <= 1048576.f &&
				   std::abs( value.z ) <= 1048576.f;
		};
		const auto valid_impulse = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z ) &&
				   std::abs( value.x ) <= 2.0f && std::abs( value.y ) <= 2.0f &&
				   std::abs( value.z ) <= 2.0f;
		};
		// CS2 ValidateSubtickMoves accumulates deltas from m_vecLastMovementImpulses (0x1cc),
		// whereas SetupMove initializes mv->m_flForwardMove/LeftMove from m_flCmd*Move only when
		// the matching direction bits in m_nButtons (0x18 / 0x600) are set.
		const auto valid_axis = []( float value ) {
			return std::isfinite( value ) && std::abs( value ) <= 2.0f ? value : 0.0f;
		};
		math::vector3 impulses{ valid_axis( *forward ), valid_axis( *left ), valid_axis( *up ) };
		if ( raw_impulses && valid_impulse( *raw_impulses ) )
		{
			impulses = *raw_impulses;
		}
		math::vector3 setup_impulses{ impulses };
		if ( raw_buttons )
		{
			setup_impulses = { ( *raw_buttons & 0x18ULL ) != 0 ? valid_axis( *forward ) : 0.0f,
							   ( *raw_buttons & 0x600ULL ) != 0 ? valid_axis( *left ) : 0.0f,
							   valid_axis( *up ) };
		}
		state result{
			*flags, { *x, *y, *z }, *velocity, *origin, *origin, impulses, *friction, *stamina,
			setup_impulses, bool( raw_buttons )
		};
		if ( !finite( result.networked_velocity ) || !finite( result.velocity ) || !finite( result.origin ) ||
			 !std::isfinite( *friction ) || *friction < 0 ||
			 *friction > 100 || !std::isfinite( *stamina ) || *stamina < 0 || *stamina > 1048576 )
		{
			return { };
		}

		return result;
	}
} // namespace systems
