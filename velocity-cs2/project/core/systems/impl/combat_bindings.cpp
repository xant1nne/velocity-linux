#include <core/systems/combat_bindings.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/features/misc/shot_logs.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/cstypes.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <dlfcn.h>
#include <map>
#include <memory>
#include <cmath>
#include <chrono>
#include <string_view>
#include <cstddef>

namespace velocity::game {
	namespace {
		struct request { const char* owner; const char* name; std::uint32_t width; combat_field field; };
		constexpr request requests[]{
			{ "C_BaseEntity", "m_vecAbsVelocity", 12, { "C_BaseEntity", "m_vecAbsVelocity" } },
			{ "C_BaseEntity", "m_iEFlags", 4, { "C_BaseEntity", "m_iEFlags" } },
			{ "CBasePlayerController", "m_nTickBase", 4, { "CBasePlayerController", "m_nTickBase" } },
			{ "CCSPlayer_AimPunchServices", "m_predictableBaseAngle", 8, { "CCSPlayer_AimPunchServices", "m_predictableBaseAngle" } },
			{ "CCSPlayer_AimPunchServices", "m_unpredictableBaseAngle", 12, { "CCSPlayer_AimPunchServices", "m_unpredictableBaseAngle" } },
			{ "CCSPlayer_ItemServices", "m_bHasHelmet", 1, { "CCSPlayer_ItemServices", "m_bHasHelmet" } },
			{ "CCSPlayer_WeaponServices", "m_flNextAttack", 4, { "CCSPlayer_WeaponServices", "m_flNextAttack" } },
			{ "CCSWeaponBaseVData", "m_WeaponType", 4, { "CCSWeaponBaseVData", "m_WeaponType" } },
			{ "CCSWeaponBaseVData", "m_flArmorRatio", 4, { "CCSWeaponBaseVData", "m_flArmorRatio" } },
			{ "CCSWeaponBaseVData", "m_flCycleTime", 4, { "CCSWeaponBaseVData", "m_flCycleTime" } },
			{ "CCSWeaponBaseVData", "m_flHeadshotMultiplier", 4, { "CCSWeaponBaseVData", "m_flHeadshotMultiplier" } },
			{ "CCSWeaponBaseVData", "m_flInaccuracyCrouch", 4, { "CCSWeaponBaseVData", "m_flInaccuracyCrouch" } },
			{ "CCSWeaponBaseVData", "m_flInaccuracyJumpApex", 4, { "CCSWeaponBaseVData", "m_flInaccuracyJumpApex" } },
			{ "CCSWeaponBaseVData", "m_flInaccuracyJumpInitial", 4, { "CCSWeaponBaseVData", "m_flInaccuracyJumpInitial" } },
			{ "CCSWeaponBaseVData", "m_flInaccuracyMove", 4, { "CCSWeaponBaseVData", "m_flInaccuracyMove" } },
			{ "CCSWeaponBaseVData", "m_flInaccuracyStand", 4, { "CCSWeaponBaseVData", "m_flInaccuracyStand" } },
			{ "CCSWeaponBaseVData", "m_flMaxSpeed", 4, { "CCSWeaponBaseVData", "m_flMaxSpeed" } },
			{ "CCSWeaponBaseVData", "m_flPenetration", 4, { "CCSWeaponBaseVData", "m_flPenetration" } },
			{ "CCSWeaponBaseVData", "m_flRange", 4, { "CCSWeaponBaseVData", "m_flRange" } },
			{ "CCSWeaponBaseVData", "m_flRangeModifier", 4, { "CCSWeaponBaseVData", "m_flRangeModifier" } },
			{ "CCSWeaponBaseVData", "m_flSpread", 4, { "CCSWeaponBaseVData", "m_flSpread" } },
			{ "CCSWeaponBaseVData", "m_nDamage", 4, { "CCSWeaponBaseVData", "m_nDamage" } },
			{ "CCSWeaponBaseVData", "m_nNumBullets", 4, { "CCSWeaponBaseVData", "m_nNumBullets" } },
			{ "CCollisionProperty", "m_vecMaxs", 12, { "CCollisionProperty", "m_vecMaxs" } },
			{ "CCollisionProperty", "m_vecMins", 12, { "CCollisionProperty", "m_vecMins" } },
			{ "CGameSceneNode", "m_angAbsRotation", 12, { "CGameSceneNode", "m_angAbsRotation" } },
			{ "CGameSceneNode", "m_bDormant", 1, { "CGameSceneNode", "m_bDormant" } },
			{ "CGameSceneNode", "m_vecAbsOrigin", 12, { "CGameSceneNode", "m_vecAbsOrigin" } },
			{ "CModelState", "m_hModel", 8, { "CModelState", "m_hModel" } },
			{ "CNetworkViewOffsetVector", "m_vecX", 4, { "CNetworkViewOffsetVector", "m_vecX" } },
			{ "CNetworkViewOffsetVector", "m_vecY", 4, { "CNetworkViewOffsetVector", "m_vecY" } },
			{ "CNetworkViewOffsetVector", "m_vecZ", 4, { "CNetworkViewOffsetVector", "m_vecZ" } },
			{ "CPlayer_MovementServices", "m_flMaxspeed", 4, { "CPlayer_MovementServices", "m_flMaxspeed" } },
			{ "CPlayer_WeaponServices", "m_hActiveWeapon", 4, { "CPlayer_WeaponServices", "m_hActiveWeapon" } },
			{ "CSkeletonInstance", "m_modelState", 4, { "CSkeletonInstance", "m_modelState" } },
			{ "C_AttributeContainer", "m_Item", 4, { "C_AttributeContainer", "m_Item" } },
			{ "C_BaseEntity", "m_fFlags", 4, { "C_BaseEntity", "m_fFlags" } },
			{ "C_BaseEntity", "m_hOwnerEntity", 4, { "C_BaseEntity", "m_hOwnerEntity" } },
			{ "C_BaseEntity", "m_flSimulationTime", 4, { "C_BaseEntity", "m_flSimulationTime" } },
			{ "C_BaseEntity", "m_iHealth", 4, { "C_BaseEntity", "m_iHealth" } },
			{ "C_BaseEntity", "m_iTeamNum", 1, { "C_BaseEntity", "m_iTeamNum" } },
			{ "C_BaseEntity", "m_pCollision", 8, { "C_BaseEntity", "m_pCollision" } },
			{ "C_BaseEntity", "m_pGameSceneNode", 8, { "C_BaseEntity", "m_pGameSceneNode" } },
			{ "C_CSPlayerPawn", "m_hHudModelArms", 4, { "C_CSPlayerPawn", "m_hHudModelArms" } },
			{ "CGameSceneNode", "m_pChild", 8, { "CGameSceneNode", "m_pChild" } },
			{ "CGameSceneNode", "m_pParent", 8, { "CGameSceneNode", "m_pParent" } },
			{ "CGameSceneNode", "m_pOwner", 8, { "CGameSceneNode", "m_pOwner" } },
			{ "CGameSceneNode", "m_pNextSibling", 8, { "CGameSceneNode", "m_pNextSibling" } },
			{ "CModelState", "m_MeshGroupMask", 8, { "CModelState", "m_MeshGroupMask" } },
			{ "C_BaseEntity", "m_vecVelocity", 12, { "C_BaseEntity", "m_vecVelocity" } },
			{ "C_BaseModelEntity", "m_vecViewOffset", 12, { "C_BaseModelEntity", "m_vecViewOffset" } },
			{ "C_BasePlayerPawn", "m_pItemServices", 8, { "C_BasePlayerPawn", "m_pItemServices" } },
			{ "C_BasePlayerPawn", "m_pMovementServices", 8, { "C_BasePlayerPawn", "m_pMovementServices" } },
			{ "C_BasePlayerPawn", "m_pWeaponServices", 8, { "C_BasePlayerPawn", "m_pWeaponServices" } },
			{ "C_BasePlayerWeapon", "m_flNextPrimaryAttackTickRatio", 4, { "C_BasePlayerWeapon", "m_flNextPrimaryAttackTickRatio" } },
			{ "C_BasePlayerWeapon", "m_flNextSecondaryAttackTickRatio", 4, { "C_BasePlayerWeapon", "m_flNextSecondaryAttackTickRatio" } },
			{ "C_BasePlayerWeapon", "m_iClip1", 4, { "C_BasePlayerWeapon", "m_iClip1" } },
			{ "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick", 4, { "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick" } },
			{ "C_BasePlayerWeapon", "m_nNextSecondaryAttackTick", 4, { "C_BasePlayerWeapon", "m_nNextSecondaryAttackTick" } },
			{ "C_CSPlayerPawn", "m_ArmorValue", 4, { "C_CSPlayerPawn", "m_ArmorValue" } },
			{ "C_CSPlayerPawn", "m_EconGloves", 1, { "C_CSPlayerPawn", "m_EconGloves" } },
			{ "C_CSPlayerPawn", "m_bNeedToReApplyGloves", 1, { "C_CSPlayerPawn", "m_bNeedToReApplyGloves" } },
			{ "C_CSPlayerPawn", "m_nEconGlovesChanged", 1, { "C_CSPlayerPawn", "m_nEconGlovesChanged" } },
			{ "C_CSPlayerPawn", "m_angEyeAngles", 12, { "C_CSPlayerPawn", "m_angEyeAngles" } },
			{ "C_CSPlayerPawn", "m_bGunGameImmunity", 1, { "C_CSPlayerPawn", "m_bGunGameImmunity" } },
			{ "C_CSPlayerPawn", "m_bWaitForNoAttack", 1, { "C_CSPlayerPawn", "m_bWaitForNoAttack" } },
			{ "C_CSPlayerPawn", "m_iShotsFired", 4, { "C_CSPlayerPawn", "m_iShotsFired" } },
			{ "C_CSPlayerPawn", "m_pAimPunchServices", 8, { "C_CSPlayerPawn", "m_pAimPunchServices" } },
			{ "C_CSWeaponBase", "m_bInReload", 1, { "C_CSWeaponBase", "m_bInReload" } },
			{ "C_CSWeaponBase", "m_fAccuracyPenalty", 4, { "C_CSWeaponBase", "m_fAccuracyPenalty" } },
			{ "C_CSWeaponBase", "m_fLastShotTime", 4, { "C_CSWeaponBase", "m_fLastShotTime" } },
			{ "C_CSWeaponBase", "m_flAttackHoldStartTime", 4, { "C_CSWeaponBase", "m_flAttackHoldStartTime" } },
			{ "C_CSWeaponBase", "m_flLastAccuracyUpdateTime", 4, { "C_CSWeaponBase", "m_flLastAccuracyUpdateTime" } },
			{ "C_CSWeaponBase", "m_flNextClientFireBulletTime", 4, { "C_CSWeaponBase", "m_flNextClientFireBulletTime" } },
			{ "C_CSWeaponBase", "m_flPostponeFireReadyFrac", 4, { "C_CSWeaponBase", "m_flPostponeFireReadyFrac" } },
			{ "C_CSWeaponBase", "m_flRecoilIndex", 4, { "C_CSWeaponBase", "m_flRecoilIndex" } },
			{ "C_CSWeaponBase", "m_flTurningInaccuracyDelta", 4, { "C_CSWeaponBase", "m_flTurningInaccuracyDelta" } },
			{ "C_CSWeaponBase", "m_nDeployTick", 4, { "C_CSWeaponBase", "m_nDeployTick" } },
			{ "C_CSWeaponBase", "m_nPostponeFireReadyTicks", 4, { "C_CSWeaponBase", "m_nPostponeFireReadyTicks" } },
			{ "C_CSWeaponBase", "m_weaponMode", 4, { "C_CSWeaponBase", "m_weaponMode" } },
			{ "C_EconEntity", "m_AttributeManager", 4, { "C_EconEntity", "m_AttributeManager" } },
			{ "C_EconEntity", "m_flFallbackWear", 4, { "C_EconEntity", "m_flFallbackWear" } },
			{ "C_EconEntity", "m_nFallbackPaintKit", 4, { "C_EconEntity", "m_nFallbackPaintKit" } },
			{ "C_EconEntity", "m_nFallbackSeed", 4, { "C_EconEntity", "m_nFallbackSeed" } },
			{ "C_EconEntity", "m_nFallbackStatTrak", 4, { "C_EconEntity", "m_nFallbackStatTrak" } },
			{ "C_EconItemView", "m_bDisallowSOC", 1, { "C_EconItemView", "m_bDisallowSOC" } },
			{ "C_EconItemView", "m_bInitialized", 1, { "C_EconItemView", "m_bInitialized" } },
			{ "C_EconItemView", "m_iItemDefinitionIndex", 2, { "C_EconItemView", "m_iItemDefinitionIndex" } },
			{ "C_EconItemView", "m_iItemIDHigh", 4, { "C_EconItemView", "m_iItemIDHigh" } },
			{ "C_EconItemView", "m_iItemID", 8, { "C_EconItemView", "m_iItemID" } },
			{ "C_EconItemView", "m_iItemIDLow", 4, { "C_EconItemView", "m_iItemIDLow" } },
		};
		std::optional<memory::module> owner_module;
		std::uint32_t spread_slot{}, inaccuracy_slot{}, accuracy_slot{};
		ballistic_surface_binding surface_binding;
		std::uintptr_t punch_function{}, shot_punch_function{}, spread_function{}, spread_seed_function{};
		struct spread_local_state {
			std::uint32_t flags{};
			math::vector3 velocity{};
			bool valid{};
		};
		spread_local_state capture_spread_local_state( std::uintptr_t pawn )
		{
			if ( !pawn || !combat_bindings_ready() ) return {};
			const auto local = latest_local_player();
			const auto entities = runtime_entities();
			const auto owner = local && entities ? entities->by_handle(local->pawn_handle) : std::nullopt;
			if ( !owner || owner->object != pawn ) return {};
			const auto flags = memory::safe_read<std::uint32_t>(pawn + combat_offset({"C_BaseEntity","m_fFlags"}));
			const auto velocity = memory::safe_read<math::vector3>(pawn + combat_offset({"C_BaseEntity","m_vecAbsVelocity"}));
			if ( !flags || !velocity ) return {};
			for ( const auto value : {velocity->x,velocity->y,velocity->z} )
				if ( !std::isfinite(value) || std::abs(value) > 100000.f ) return {};
			return {*flags,*velocity,true};
		}
		struct spread_observation {
			int command{ -1 }, tick{}, prediction_command{ -1 }, item{};
			std::uintptr_t pawn{}, weapon{};
			std::chrono::steady_clock::time_point recorded{};
			std::uint32_t seed{};
			math::vector3 corrected{}, punch{}, eye{}, target{}, engine_angle{};
			std::chrono::steady_clock::time_point engine_seed_time{};
			std::uint32_t engine_seed{};
			int engine_tick{};
			float inaccuracy{}, spread{}, recoil{};
			spread_local_state local_state;
		};
		thread_local spread_observation spread_observed;
		void observe_engine_spread( std::int16_t item, int bullets, int mode, unsigned seed,
			float inaccuracy, float spread, float recoil, float* horizontal, float* vertical )
		{
			using function = void ( * )( std::int16_t, int, int, unsigned, float, float, float, float*, float* );
			reinterpret_cast<function>( spread_function )( item, bullets, mode, seed, inaccuracy, spread, recoil, horizontal, vertical );
			const auto& expected = spread_observed;
			if ( expected.command >= 0 && item == expected.item &&
				 std::chrono::steady_clock::now( ) - expected.recorded < std::chrono::milliseconds( 250 ) )
			{
				if ( seed == expected.seed + 1u &&
					(std::abs(inaccuracy - expected.inaccuracy) > .003f || std::abs(spread - expected.spread) > .001f ||
					 std::abs(recoil - expected.recoil) > .05f) )
				{
					features::misc::g_shot_logs.note_prediction_error(expected.command, true);
					velocity::debug::log("[rage] spread-input command=%d expected=%.6f,%.6f,%.4f actual=%.6f,%.6f,%.4f",
						expected.command,expected.inaccuracy,expected.spread,expected.recoil,inaccuracy,spread,recoil);
					const auto actual = capture_spread_local_state(expected.pawn);
					const auto& before = expected.local_state;
					velocity::debug::log("[rage] accuracy-state command=%d scoped=%d before_valid=%d before_flags=0x%x before_velocity=(%.3f,%.3f,%.3f) actual_valid=%d actual_flags=0x%x actual_velocity=(%.3f,%.3f,%.3f)",
						expected.command,int(expected.command == expected.prediction_command),int(before.valid),before.flags,
						before.velocity.x,before.velocity.y,before.velocity.z,int(actual.valid),actual.flags,
						actual.velocity.x,actual.velocity.y,actual.velocity.z);
				}
			}
		}
		std::uint32_t observe_engine_seed( void* object, const math::vector3* angles, int tick )
		{
			const auto seed = reinterpret_cast<std::uint32_t ( * )( void*, const math::vector3*, int )>( spread_seed_function )( object, angles, tick );
			auto& expected = spread_observed;
			const bool scoped = expected.command == expected.prediction_command;
			const bool nearby = expected.pawn && reinterpret_cast<std::uintptr_t>( object ) == expected.pawn &&
				std::chrono::steady_clock::now( ) - expected.recorded < std::chrono::milliseconds( 250 );
			if ( angles && expected.command >= 0 && ( scoped || nearby ) )
			{
				expected.engine_seed = seed; expected.engine_tick = tick; expected.engine_angle = *angles;
				expected.engine_seed_time = std::chrono::steady_clock::now( );
				const bool same_angles = std::abs( angles->x - expected.corrected.x ) < .0001f &&
					std::abs( angles->y - expected.corrected.y ) < .0001f && std::abs( angles->z - expected.corrected.z ) < .0001f;
				if ( seed != expected.seed && (scoped || same_angles) )
				{
					features::misc::g_shot_logs.note_prediction_error(expected.command, true);
					velocity::debug::log("[rage] seed-mismatch command=%d expected_tick=%d actual_tick=%d expected_seed=%u actual_seed=%u angle_match=%d",
						expected.command, expected.tick, tick, expected.seed, seed, int(same_angles));
				}
			}
			return seed;
		}
		bool code_range( const memory::module& module, std::uintptr_t address, std::size_t size )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && segment.executable && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		std::uint32_t word( std::span<const std::byte> bytes, unsigned at ) { std::uint32_t value{}; std::memcpy( &value, bytes.data( ) + at, 4 ); return value; }
		bool discover_functions( const memory::module& module, const auto& schema )
		{
			const auto offset = [ & ]( combat_field field ) { for ( const auto& entry : schema ) if ( entry.first == field.key ) return entry.second; return 0u; };
			const auto table = memory::find_vtable_by_rtti( module.base, "C_CSWeaponBase" );
			if ( !table ) return false;
			unsigned spreads{}, inaccuracies{}, accuracies{};
			for ( unsigned i = 0; i < 1024; ++i )
			{
				const auto method = memory::safe_read<std::uintptr_t>( table + i * 8 ).value_or( 0 );
				if ( !code_range( module, method, 1 ) ) break;
				if ( !code_range( module, method, 1024 ) ) continue;
				const auto bytes = std::span( reinterpret_cast<const std::byte*>( method ), 1024 );
				if ( memory::resolve_in_bytes( bytes.first( 58 ), "48 63 87 ? ? ? ? 48 8b 97 ? ? ? ? 83 f8 01 76 ? f3 0f 10 82 ? ? ? ? c3", method ) == method && word( bytes, 3 ) == offset( { "C_CSWeaponBase", "m_weaponMode" } ) && word( bytes, 23 ) == offset( { "CCSWeaponBaseVData", "m_flSpread" } ) ) { spread_slot = i; ++spreads; }
				if ( memory::resolve_in_bytes( bytes.first( 31 ), "55 48 89 e5 41 57 41 56 41 55 49 89 d5 41 54 49 89 f4 53 48 89 fb 48 83 ec ? e8 ? ? ? ?", method ) == method )
				{
					const auto load = memory::resolve_in_bytes( bytes.first( 192 ), "f3 0f 10 ab ? ? ? ?", method );
					if ( load && word( bytes, unsigned( load - method ) + 4 ) == offset( { "C_CSWeaponBase", "m_fAccuracyPenalty" } ) ) { inaccuracy_slot = i; ++inaccuracies; }
				}
				if ( memory::resolve_in_bytes( bytes.first( 19 ), "55 48 89 e5 41 54 53 48 89 fb 48 83 ec ? e8 ? ? ? ?", method ) == method )
				{
					const auto penalty = memory::resolve_in_bytes( bytes.first( 384 ), "f3 0f 11 8b ? ? ? ?", method ), time = memory::resolve_in_bytes( bytes.first( 384 ), "f3 0f 11 83 ? ? ? ?", method );
					if ( penalty && time && word( bytes, unsigned( penalty - method ) + 4 ) == offset( { "C_CSWeaponBase", "m_fAccuracyPenalty" } ) && word( bytes, unsigned( time - method ) + 4 ) == offset( { "C_CSWeaponBase", "m_flLastAccuracyUpdateTime" } ) ) { accuracy_slot = i; ++accuracies; }
				}
			}
			unsigned punches{};
			for ( const auto method : memory::find_patterns( module, "48 8b bf ? ? ? ? 40 0f b6 f6 e9 ? ? ? ?" ) )
			{
				const auto bytes = std::span( reinterpret_cast<const std::byte*>( method ), 16 );
				if ( word( bytes, 3 ) != offset( { "C_CSPlayerPawn", "m_pAimPunchServices" } ) ) continue;
				const auto target = memory::resolve_in_bytes( bytes.subspan( 11 ), "> e9 ? ? ? ?", method + 11 );
				if ( !code_range( module, target, 26 ) || memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( target ), 26 }, "55 48 89 e5 41 56 41 55 41 54 41 89 f4 53 48 89 fb 48 83 ec ? 48 8b 47 ?", target ) != target ) return false;
				punch_function = target; ++punches;
			}
			unsigned surfaces{};
			std::uintptr_t surface_site{};
			// The shot construction path passes its native tick/fraction to the
			// aim-punch service with the shot multiplier enabled.
			const auto shot_sites = memory::find_patterns( module, "48 8b 85 ? ? ? ? 4c 89 e6 ba 01 00 00 00 48 8b b8 ? ? ? ? e8 ? ? ? ?" );
			if ( shot_sites.size( ) == 1 && code_range( module, shot_sites[ 0 ], 27 ) )
			{
				const auto site = shot_sites[ 0 ];
				const auto bytes = std::span( reinterpret_cast<const std::byte*>( site ), 27 );
				const auto target = memory::resolve_in_bytes( bytes.subspan( 22 ), "> e8 ? ? ? ?", site + 22 );
				if ( word( bytes, 18 ) == offset( { "C_CSPlayerPawn", "m_pAimPunchServices" } ) && code_range( module, target, 30 ) &&
					memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( target ), 30 }, "55 48 8d 4f ? 48 89 e5 41 55 44 0f b6 ea 41 54 48 8d 57 ? 49 89 f4", target ) == target )
					shot_punch_function = target;
			}

			for ( const auto site : memory::find_patterns( module, "66 89 43 ? f3 0f 10 43 ? 48 8d 05 ? ? ? ? 4c 89 ee 4c 89 e7" ) )
			{
				if ( !code_range( module, site, 104 ) ) continue;
				const auto bytes = std::span( reinterpret_cast<const std::byte*>( site ), 104 );
				const auto key = memory::resolve_in_bytes( bytes.subspan( 9, 7 ), "48 8d 05 * ? ? ? ?", site + 9 );
				if ( memory::read_string( key, 64 ) != "bulletPenetrationDistanceModifier" ) continue;
				const auto damage_key = memory::resolve_in_bytes( bytes.subspan( 78, 7 ), "48 8d 05 * ? ? ? ?", site + 78 );
				if ( memory::read_string( damage_key, 64 ) != "bulletPenetrationDamageModifier" || memory::resolve_in_bytes( bytes.subspan( 61, 10 ), "f3 0f 11 43 ? f3 0f 10 43 ?", site + 61 ) != site + 61 || memory::resolve_in_bytes( bytes.subspan( 97, 5 ), "f3 0f 11 43 ?", site + 97 ) != site + 97 ) continue;
				surface_binding.material = std::to_integer<unsigned>( bytes[ 3 ] ); surface_binding.penetration = std::to_integer<unsigned>( bytes[ 8 ] ); surface_binding.damage = std::to_integer<unsigned>( bytes[ 70 ] );
				if ( std::to_integer<unsigned>( bytes[ 65 ] ) != surface_binding.penetration || std::to_integer<unsigned>( bytes[ 101 ] ) != surface_binding.damage || surface_binding.penetration == surface_binding.damage || surface_binding.material == surface_binding.damage || surface_binding.material == surface_binding.penetration || surface_binding.penetration % 4 || surface_binding.damage % 4 || surface_binding.material % 2 ) return false;
				surface_site = site;
				++surfaces;
			}
			if ( surfaces != 1 ) { std::fprintf( stderr, "[velocity] native ballistic surface layout rejected: matches=%u\n", surfaces ); return false; }
			// TraceShape returns a physics surface. The game resolves its index into
			// CGameSurfacePropertiesList before reading the compact ballistic data.
			const auto surface_getter = memory::resolve_in_module( module, "48 63 47 ? 48 8b 15 ? ? ? ? 48 c1 e0 ? 48 03 42 ? c3" );
			surface_binding.vtable = memory::find_vtable_by_rtti( module.base, "CGameSurfacePropertiesList" );
			if ( !surface_binding.vtable || !code_range( module, surface_getter, 20 ) ) return false;
			const auto getter = std::span( reinterpret_cast<const std::byte*>( surface_getter ), 20 );
			surface_binding.storage = memory::resolve_in_bytes( getter.subspan( 4, 7 ), "48 8b 15 * ? ? ? ?", surface_getter + 4 );
			surface_binding.index = std::to_integer<unsigned>( getter[ 3 ] );
			const auto shift = std::to_integer<unsigned>( getter[ 14 ] );
			surface_binding.entries = std::to_integer<unsigned>( getter[ 18 ] );
			if ( shift < 5 || shift > 8 || surface_binding.index % 4 || surface_binding.index > 128 || surface_binding.entries % 8 || surface_binding.entries > 128 ||
				 !std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && segment.writable && surface_binding.storage >= segment.begin && surface_binding.storage < segment.end && 8 <= segment.end - surface_binding.storage; } ) ) return false;
			surface_binding.stride = 1u << shift;
			if ( surface_binding.penetration + 4 > surface_binding.stride || surface_binding.damage + 4 > surface_binding.stride || surface_binding.material + 2 > surface_binding.stride ) return false;
			const auto init = memory::safe_read<std::uintptr_t>( surface_binding.vtable ).value_or( 0 );
			const auto copy = memory::safe_read<std::uintptr_t>( surface_binding.vtable + 8 ).value_or( 0 );
			const auto loader = memory::safe_read<std::uintptr_t>( surface_binding.vtable + 16 ).value_or( 0 );
			if ( !code_range( module, init, 256 ) || !code_range( module, copy, 24 ) || !loader || surface_site < loader || surface_site - loader > 0x1000 ) return false;
			const auto reset = memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( init ), 256 }, "c7 47 ? 00 00 00 00 85 f6", init );
			if ( !reset ) return false;
			surface_binding.count = memory::safe_read<std::uint8_t>( reset + 2 ).value_or( 255 );
			const auto copy_code = std::span( reinterpret_cast<const std::byte*>( copy ), 24 );
			if ( surface_binding.count < 8 || surface_binding.count % 4 || surface_binding.count + 4 > surface_binding.entries ||
				 memory::resolve_in_bytes( copy_code, "48 8b 47 ? 48 63 f6 48 63 d2 48 c1 e6 ? 48 c1 e2 ? 48 01 c6 48 01 d0", copy ) != copy ||
				 std::to_integer<unsigned>( copy_code[ 3 ] ) != surface_binding.entries || std::to_integer<unsigned>( copy_code[ 13 ] ) != shift || std::to_integer<unsigned>( copy_code[ 17 ] ) != shift ) return false;

			spread_function = memory::resolve_in_module( module, "55 48 89 e5 41 57 41 56 4d 89 ce 41 55 41 89 cd 41 54 41 89 fc 53 89 fb 48 83 ec ? 48 8b 05 ? ? ? ? 89 75 ? 89 55 ? f3 0f 11 45 ? f3 0f 11 4d ?" );
			if ( !code_range( module, spread_function, 160 ) ) return false;
			const auto seed_call = memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( spread_function ), 160 }, "44 89 ef e8 ? ? ? ?", spread_function );
			if ( !seed_call ) return false;
			const auto seed_stub = memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( seed_call + 3 ), 5 }, "> e8 ? ? ? ?", seed_call + 3 );
			if ( !code_range( module, seed_stub, 12 ) ) return false;
			const auto seed_got = memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( seed_stub ), 12 }, "41 bb ? ? ? ? ff 25 * ? ? ? ?", seed_stub );
			if ( !seed_got || memory::safe_read<std::uintptr_t>( seed_got ) != memory::get_module_export( "libtier0.so:RandomSeed" ) ) return false;
			// This function hashes the rounded pitch, yaw and tick in the Linux
			// client. Keep it optional so a changed signature only disables no-spread.
			const auto candidates = memory::find_patterns( module, "55 89 d0 48 89 e5 53 48 81 ec ? ? ? ? f3 0f 10 06 0f 2f 05 ? ? ? ?" );
			if ( candidates.size( ) == 1 && code_range( module, candidates[ 0 ], 0x130 ) )
			{
				const auto code = std::span( reinterpret_cast<const std::byte*>( candidates[ 0 ] ), 0x130 );
				if ( memory::resolve_in_bytes( code, "48 8d b5 ? ? ? ? 48 89 df ba 0c 00 00 00 e8 ? ? ? ? 48 89 df e8 ? ? ? ? 8b 45 ?", candidates[ 0 ] ) )
					spread_seed_function = candidates[ 0 ];
			}
			std::fprintf( stderr, "[velocity] native combat methods: spread=%u/%u inaccuracy=%u/%u accuracy=%u/%u punch=%zx/%u\n", spread_slot, spreads, inaccuracy_slot, inaccuracies, accuracy_slot, accuracies, punch_function ? punch_function - module.base : 0, punches );
			std::fprintf( stderr, "[velocity] native firing dependencies: shot-punch=%s spread-seed=%s\n",
				shot_punch_function ? "resolved" : "missing (fire unavailable)",
				spread_seed_function ? "resolved" : "missing (spread correction unavailable)" );
			return spreads == 1 && inaccuracies == 1 && accuracies == 1 && punches == 1 && spread_function;
		}
		std::atomic<bool> ready{};
		std::array<std::pair<std::uint64_t, std::uint32_t>, std::size( requests )> offsets;
		bool install_spread_observers( const memory::module& module )
		{
			if ( !spread_seed_function ) return false;
			// Static ELF audit: docs/COMBAT_AUDIT_SIGNATURES.json. This stores no code addresses.
			struct observer_build { std::string_view elf_build_id; std::size_t callsites; };
			static constexpr observer_build verified_builds[]{
				{"a14cb5ccafed788555392ab057e10d798adc3c2c",1}
			};
			std::size_t expected_calls=2;
			for ( const auto& build : verified_builds ) if (module.build_id==build.elf_build_id) expected_calls=build.callsites;
			const auto sites = memory::find_patterns( module, "4c 89 c6 f3 0f 11 85 ? ? ? ? 4c 89 85 ? ? ? ? e8 ? ? ? ?" );
			std::vector<std::uintptr_t> calls;
			for ( auto site : sites )
			{
				const auto call = site + 18;
				if ( code_range( module, call, 5 ) && memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( call ), 5 }, "> e8 ? ? ? ?", call ) == spread_seed_function ) calls.push_back( call );
			}
			if ( calls.size( ) != expected_calls ) return false;
			static auto* hooks = new std::array<hooking::relative_call, 2>;
			for ( std::size_t i = 0; i < calls.size( ); ++i )
			{
				if ( !( *hooks )[ i ].bind( module, calls[ i ] - module.base, spread_seed_function, reinterpret_cast<std::uintptr_t>( &observe_engine_seed ) ) || !( *hooks )[ i ].set_enabled( true ) )
				{
					for ( std::size_t j = 0; j <= i; ++j ) ( void )( *hooks )[ j ].restore( );
					return false;
				}
			}
			return true;
		}
		bool install_spread_input_observer( const memory::module& module )
		{
			const auto sites = memory::find_patterns( module, "f3 0f 10 95 ? ? ? ? f3 0f 10 8d ? ? ? ? f3 0f 10 85 ? ? ? ? e8 ? ? ? ?" );
			std::vector<std::uintptr_t> calls;
			for ( const auto site : sites ) {
				const auto call = site + 24;
				if ( code_range( module, call, 5 ) && memory::resolve_in_bytes( { reinterpret_cast<const std::byte*>( call ), 5 }, "> e8 ? ? ? ?", call ) == spread_function ) calls.push_back( call );
			}
			if ( calls.size( ) != 1 ) return false;
			static auto* hook = new hooking::relative_call;
			return hook->bind( module, calls[ 0 ] - module.base, spread_function, reinterpret_cast<std::uintptr_t>( &observe_engine_spread ) ) && hook->set_enabled( true );
		}
	}
	void poll_combat_bindings( )
	{
		if ( ready.load( std::memory_order_acquire ) ) return;
		const auto module = memory::find_module( "libclient.so" );
		if ( !module ) return;
		static std::uintptr_t rejected{};
		if ( rejected == module->base ) return;
		std::unique_ptr<void, int ( * )( void* )> hold( dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ), &dlclose );
		if ( !hold ) return;
		std::map<std::string_view, systems::schema_class> owners;
		auto result = offsets;
		unsigned i{};
		for ( const auto& field : requests )
		{
			auto owner = owners.find( field.owner );
			if ( owner == owners.end( ) )
			{
				const auto type = systems::discover_schema_class( *module, field.owner );
				if ( !type ) { rejected = module->base; std::fprintf( stderr, "[velocity] native combat schema missing: %s\n", field.owner ); return; }
				owner = owners.emplace( field.owner, *type ).first;
			}
			const auto value = owner->second.fields.find( fnv1a::runtime_hash( field.name ) );
			if ( owner->second.size < field.width || value == owner->second.fields.end( ) || value->second > owner->second.size - field.width ) { rejected = module->base; std::fprintf( stderr, "[velocity] native combat field rejected: %s::%s\n", field.owner, field.name ); return; }
			result[ i++ ] = { field.field.key, value->second };
		}
		std::sort( result.begin( ), result.end( ) );
		if ( !discover_functions( *module, result ) ) { rejected = module->base; return; }
		const bool seed_observer = install_spread_observers( *module );
		const bool spread_observer = install_spread_input_observer( *module );
		std::fprintf(stderr,"[velocity] spread diagnostics: seed-observer=%s input-observer=%s\n",
			seed_observer ? "active" : "unavailable", spread_observer ? "active" : "unavailable");
		owner_module = *module; offsets = result; ( void )hold.release( ); ready.store( true, std::memory_order_release );

		std::fprintf( stderr, "[velocity] native combat schema: %zu fields, immutable runtime binding\n", offsets.size( ) );
	}
	bool combat_bindings_ready( ) { return ready.load( std::memory_order_acquire ); }
	std::uint32_t combat_offset( combat_field field )
	{
		if ( !ready.load( std::memory_order_acquire ) ) return 0;
		const auto value = std::lower_bound( offsets.begin( ), offsets.end( ), field.key, []( const auto& entry, auto key ) { return entry.first < key; } );
		return value != offsets.end( ) && value->first == field.key ? value->second : 0;
	}
	std::optional<ballistic_surface> read_ballistic_surface( std::uintptr_t surface )
	{
		if ( !combat_bindings_ready( ) || !surface ) return {};
		return read_ballistic_surface( surface, surface_binding );
	}
	std::optional<ballistic_surface> read_ballistic_surface( std::uintptr_t surface, const ballistic_surface_binding& binding )
	{
		if ( !surface || !binding.storage || !binding.vtable || binding.stride < 16 || binding.stride > 256 ) return {};
		const auto index = memory::safe_read<int>( surface + binding.index );
		const auto table = memory::safe_read<std::uintptr_t>( binding.storage ).value_or( 0 );
		if ( !index || *index < 0 || !table || memory::safe_read<std::uintptr_t>( table ) != binding.vtable ) return {};
		const auto count = memory::safe_read<int>( table + binding.count );
		const auto entries = memory::safe_read<std::uintptr_t>( table + binding.entries ).value_or( 0 );
		if ( !count || *count <= 0 || *count > 65536 || *index >= *count || !entries || entries > UINTPTR_MAX - std::size_t( *count ) * binding.stride ) return {};
		const auto data = entries + std::size_t( *index ) * binding.stride;
		// Batch-read the surface entry in one copy_read instead of 3 separate syscalls.
		std::array<std::byte, 256> raw_entry{};
		if ( !memory::copy_read( data, raw_entry.data( ), binding.stride ) ) return {};
		float penetration{}, damage{};
		std::uint16_t material{};
		if ( binding.penetration + sizeof( float ) > binding.stride ||
			 binding.damage + sizeof( float ) > binding.stride ||
			 binding.material + sizeof( std::uint16_t ) > binding.stride ) return {};
		std::memcpy( &penetration, raw_entry.data( ) + binding.penetration, sizeof( float ) );
		std::memcpy( &damage, raw_entry.data( ) + binding.damage, sizeof( float ) );
		std::memcpy( &material, raw_entry.data( ) + binding.material, sizeof( std::uint16_t ) );
		if ( !std::isfinite( penetration ) || !std::isfinite( damage ) || penetration < 0 || penetration > 100 || damage < 0 || damage > 1 ) return {};
		return ballistic_surface{ penetration, damage, material };
	}

	std::optional<spread_pattern> native_spread_pattern( int seed, float inaccuracy, float spread, float recoil, int item, int bullets, int mode )
	{
		if ( !combat_bindings_ready() || !std::isfinite(inaccuracy) || !std::isfinite(spread) || !std::isfinite(recoil) ||
			inaccuracy < 0.f || spread < 0.f || recoil < 0.f || mode<0 || mode>1 ||
			item<0 || item>65535 || bullets < 1 || bullets > spread_pattern::capacity ) return {};
		std::array<float, spread_pattern::capacity> horizontal{}, vertical{};
		using function = void (*)(std::int16_t, int, int, unsigned, float, float, float, float*, float*);
		reinterpret_cast<function>(spread_function)(std::int16_t(item), bullets, mode, unsigned(seed)+1,
			inaccuracy, spread, recoil, horizontal.data(), vertical.data());
		spread_pattern result;
		result.count = bullets;
		for ( int i = 0; i < bullets; ++i ) {
			if ( !std::isfinite(horizontal[i]) || !std::isfinite(vertical[i]) ) return {};
			result.offsets[i] = { horizontal[i], vertical[i] };
		}
		return result;
	}
	std::optional<math::vector2> native_calculate_spread( int seed, float inaccuracy, float spread, float recoil, int item, int bullets, int mode )
	{
		const auto pattern = native_spread_pattern(seed, inaccuracy, spread, recoil, item, bullets, mode);
		return pattern ? std::optional{pattern->offsets[0]} : std::nullopt;
	}
	std::optional<std::uint32_t> native_spread_seed( const math::vector3& angles, int tick )
	{
		if ( !combat_bindings_ready( ) || !spread_seed_function || tick <= 0 || !std::isfinite( angles.x ) || !std::isfinite( angles.y ) || !std::isfinite( angles.z ) ) return {};
		return reinterpret_cast<std::uint32_t ( * )( void*, const math::vector3*, int )>( spread_seed_function )( nullptr, &angles, tick );
	}
	void record_spread_diagnostic( int command, int tick, std::uintptr_t pawn, std::uintptr_t weapon, const math::vector3& corrected, const math::vector3& punch, const math::vector3& eye, const math::vector3& target, int item, float inaccuracy, float spread, float recoil )
	{
		const auto seed = native_spread_seed( corrected, tick );
		if ( !seed ) { spread_observed.command = -1; return; }
		spread_observed.command = command; spread_observed.tick = tick; spread_observed.seed = *seed; spread_observed.pawn = pawn; spread_observed.weapon = weapon;
		spread_observed.recorded = std::chrono::steady_clock::now( );
		spread_observed.corrected = corrected; spread_observed.punch = punch; spread_observed.item = item;
		spread_observed.eye = eye; spread_observed.target = target; spread_observed.engine_seed_time = {};
		spread_observed.inaccuracy = inaccuracy; spread_observed.spread = spread; spread_observed.recoil = recoil;
		spread_observed.local_state = capture_spread_local_state(pawn);
	}
	int enter_spread_prediction( int command )
	{
		const int previous = spread_observed.prediction_command;
		spread_observed.prediction_command = command;
		return previous;
	}
	void leave_spread_prediction( int previous ) { spread_observed.prediction_command = previous; }

	std::optional<float> native_weapon_spread( std::uintptr_t weapon )
	{
		if ( !combat_bindings_ready( ) || !weapon ) return {};
		const auto fn = memory::get_vfunc( weapon, spread_slot );
		if ( !code_range( *owner_module, fn, 1 ) ) return {};
		const auto value = reinterpret_cast<float ( * )( std::uintptr_t )>( fn )( weapon );
		return std::isfinite( value ) && value >= 0 && value <= 2 ? std::optional{ value } : std::nullopt;
	}
	std::optional<float> native_weapon_inaccuracy( std::uintptr_t weapon, bool update )
	{
		if ( !combat_bindings_ready( ) || !weapon ) return {};
		const auto fn = memory::get_vfunc( weapon, inaccuracy_slot ), refresh = memory::get_vfunc( weapon, accuracy_slot );
		const auto begin = combat_offset( { "C_CSWeaponBase", "m_flTurningInaccuracyDelta" } ), end = combat_offset( { "C_CSWeaponBase", "m_flRecoilIndex" } );
		if ( end < begin || end - begin + 4 > 256 || !code_range( *owner_module, fn, 1 ) || !code_range( *owner_module, refresh, 1 ) ) return {};
		std::array<std::byte, 256> saved;
		const auto size = end - begin + 4;
		if ( !memory::copy_read( weapon + begin, saved.data( ), size ) ) return {};
		if ( update ) reinterpret_cast<void ( * )( std::uintptr_t )>( refresh )( weapon );
		const auto value = reinterpret_cast<float ( * )( std::uintptr_t, float*, float* )>( fn )( weapon, nullptr, nullptr );
		if ( !memory::copy_write( weapon + begin, saved.data( ), size ) ) return {};
		return std::isfinite( value ) && value >= 0 && value <= 2 ? std::optional{ value } : std::nullopt;
	}
	std::optional<math::vector3> native_aim_punch( std::uintptr_t pawn )
	{
		if ( !combat_bindings_ready( ) || !pawn ) return {};
		const auto services = memory::safe_read<std::uintptr_t>( pawn + combat_offset( { "C_CSPlayerPawn", "m_pAimPunchServices" } ) ).value_or( 0 );
		if ( !services ) return {};
		const auto value = reinterpret_cast<math::vector3 ( * )( std::uintptr_t, unsigned )>( punch_function )( services, 0 );
		return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z ) && value.length_sqr( ) < 1000000 ? std::optional{ value } : std::nullopt;
	}
	std::optional<math::vector3> native_shot_punch( std::uintptr_t pawn, int tick, float fraction )
	{
		if ( !combat_bindings_ready( ) || !shot_punch_function || !pawn || tick <= 0 || !std::isfinite( fraction ) || fraction < 0.f || fraction >= 1.f ) return {};
		const auto services = memory::safe_read<std::uintptr_t>( pawn + combat_offset( { "C_CSPlayerPawn", "m_pAimPunchServices" } ) ).value_or( 0 );
		if ( !services ) return {};
		const cstypes::tick_fraction shot_time{ tick, fraction };
		const auto value = reinterpret_cast<math::vector3 ( * )( std::uintptr_t, const cstypes::tick_fraction*, unsigned )>( shot_punch_function )( services, &shot_time, 1 );
		return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z ) && value.length_sqr( ) < 1000000 ? std::optional{ value } : std::nullopt;
	}

}
