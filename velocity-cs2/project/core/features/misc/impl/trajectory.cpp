
// ================================================================================
// Powered by @imguisource_bot | Channels: @ImGui_Source_FIXNEY, @il2cpp_src
// ================================================================================

#include <core/features/misc/trajectory.hpp>
#include <core/features/misc/straight_throw.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/settings.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/input_angles.hpp>
#include <core/systems/view.hpp>
#include <core/systems/weapon_data.hpp>
#include <utilities/cstypes.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <dlfcn.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <optional>
#include <unordered_set>
#include <vector>

namespace velocity::game {
	namespace {
		constexpr std::uint32_t grenade_collision_mask =
			static_cast<std::uint32_t>( 0x2000c3001u | 0x001c3003u );
		constexpr float k_pass_player_nudge = 3.5f;
		constexpr int k_thrower_collision_skip_ticks = 18;
		constexpr float k_gravity_scale = 0.4f;
		constexpr float k_elasticity = 0.45f;
		constexpr float k_hull_size = 2.0f;
		constexpr float k_forward_offset = 22.0f;
		constexpr float k_pull_back = 6.0f;
		constexpr float k_stop_speed_sq = 400.0f;
		constexpr float k_steep_bounce_speed_sq = 96000.0f;
		constexpr float k_steep_bounce_normal_z = 0.7f;
		constexpr int k_max_ticks = 4096;
		constexpr int k_ticks_per_point = 2;
		constexpr int k_max_bounces = 20;
		constexpr float k_throw_cooldown = 0.75f;
		constexpr float k_missing_grace = 0.1f;
		constexpr float k_fade_duration = 0.75f;
		constexpr float k_player_hit_fraction_threshold = 0.7f;
		constexpr float k_player_dampen_dot_threshold = 0.5f;
		constexpr float k_min_preview_interval = 0.03f;

		struct trajectory_schema {
			std::uint32_t node{}, origin{}, velocity{}, health{}, team{}, services{}, active_weapon{}, data{};
			std::uint32_t vdata_type{}, vdata_name{}, vdata_throw{}, pin{}, throw_time{}, strength{}, thrower{};
			std::uint32_t initial_pos{}, initial_vel{}, explode_tick{}, smoke_tick{}, decoy_tick{}, dormant{}, armor{}, alive{}, pawn_handle{};
			std::uintptr_t pawn_vtable{}, controller_vtable{};
			std::array<std::uintptr_t, 5> projectile_vtables{};
			input_angle_binding input;
		};
		trajectory_schema offsets;
		std::atomic<int> binding_state{};
		bool bind_trajectory_schema( std::uintptr_t base )
		{
			const bool ready = [ base ] {
				trajectory_schema candidate;
				struct request { const char* owner; const char* name; std::uint32_t trajectory_schema::* member; };
				constexpr request required[]{
					{ "C_BaseEntity", "m_pGameSceneNode", &trajectory_schema::node },
					{ "CGameSceneNode", "m_vecAbsOrigin", &trajectory_schema::origin },
					{ "C_BaseEntity", "m_vecAbsVelocity", &trajectory_schema::velocity },
					{ "C_BaseEntity", "m_iHealth", &trajectory_schema::health },
					{ "C_BaseEntity", "m_iTeamNum", &trajectory_schema::team },
					{ "C_BasePlayerPawn", "m_pWeaponServices", &trajectory_schema::services },
					{ "CPlayer_WeaponServices", "m_hActiveWeapon", &trajectory_schema::active_weapon },
					{ "CCSWeaponBaseVData", "m_WeaponType", &trajectory_schema::vdata_type },
					{ "CCSWeaponBaseVData", "m_szName", &trajectory_schema::vdata_name },
					{ "CCSWeaponBaseVData", "m_flThrowVelocity", &trajectory_schema::vdata_throw },
					{ "C_BaseCSGrenade", "m_bPinPulled", &trajectory_schema::pin },
					{ "C_BaseCSGrenade", "m_fThrowTime", &trajectory_schema::throw_time },
					{ "C_BaseCSGrenade", "m_flThrowStrength", &trajectory_schema::strength },
					{ "C_BaseGrenade", "m_hThrower", &trajectory_schema::thrower },
					{ "C_BaseCSGrenadeProjectile", "m_vInitialPosition", &trajectory_schema::initial_pos },
					{ "C_BaseCSGrenadeProjectile", "m_vInitialVelocity", &trajectory_schema::initial_vel },
					{ "C_BaseCSGrenadeProjectile", "m_nExplodeEffectTickBegin", &trajectory_schema::explode_tick },
					{ "C_SmokeGrenadeProjectile", "m_nSmokeEffectTickBegin", &trajectory_schema::smoke_tick },
					{ "C_DecoyProjectile", "m_nDecoyShotTick", &trajectory_schema::decoy_tick },
					{ "CGameSceneNode", "m_bDormant", &trajectory_schema::dormant },
					{ "C_CSPlayerPawn", "m_ArmorValue", &trajectory_schema::armor },
					{ "CCSPlayerController", "m_bPawnIsAlive", &trajectory_schema::alive },
					{ "CCSPlayerController", "m_hPlayerPawn", &trajectory_schema::pawn_handle },
				};
				for ( const auto& field : required )
				{
					const auto value = systems::schemas::try_lookup( field.owner, fnv1a::runtime_hash( field.name ) );
					if ( !value )
					{
						std::fprintf( stderr, "[velocity] trajectory disabled: missing runtime schema %s::%s\n", field.owner, field.name );
						return false;
					}
					candidate.*field.member = *value;
				}
				candidate.pawn_vtable = memory::find_vtable_by_rtti( base, "C_CSPlayerPawn" );
				candidate.controller_vtable = memory::find_vtable_by_rtti( base, "CCSPlayerController" );
				if ( !candidate.pawn_vtable || !candidate.controller_vtable ) return false;
				constexpr std::array projectile_names{ "C_HEGrenadeProjectile", "C_FlashbangProjectile", "C_SmokeGrenadeProjectile", "C_MolotovProjectile", "C_DecoyProjectile" };
				for ( std::size_t i = 0; i < projectile_names.size( ); ++i )
				{
					candidate.projectile_vtables[ i ] = memory::find_vtable_by_rtti( base, projectile_names[ i ] );
					if ( !candidate.projectile_vtables[ i ] ) return false;
				}
				const auto client = memory::find_module( "libclient.so" );
				const auto input = client && client->base == base ? discover_input_angles( *client ) : std::nullopt;
				if ( !input )
				{
					std::fprintf( stderr, "[velocity] trajectory disabled: native input angle discovery failed\n" );
					return false;
				}
				const auto vdata = discover_weapon_vdata_offset( *client );
				if ( !vdata )
				{
					std::fprintf( stderr, "[velocity] trajectory disabled: native weapon VData accessor discovery failed\n" );
					return false;
				}
				candidate.data = *vdata;
				candidate.input = *input;
				offsets = candidate;
				return true;
			}( );
			return ready;
		}

		template <class T> std::optional<T> field( std::uintptr_t object, std::uint32_t offset )
		{
			if ( !object || offset > std::numeric_limits<std::uintptr_t>::max( ) - object ) return { };
			return memory::safe_read<T>( object + offset );
		}
		bool finite( const math::vector3& v )
		{
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) && v.length_sqr( ) <= 1e12f;
		}

		struct trajectory {
			std::vector<math::vector3> points, bounces;
			math::vector3 end_pos{ };
			float duration{ };
			int end_tick{ -1 };
			bool valid{ };
		};
		struct damage_info {
			int damage{ };
			bool lethal{ };
		};
		struct flight {
			std::uintptr_t object{ };
			std::uint32_t weapon_hash{ }, thrower{ };
			trajectory traj;
			std::chrono::steady_clock::time_point thrown{ }, seen{ }, detonated_at{ };
			bool detonated{ }, has_damage{ };
		};
		struct preview {
			trajectory traj;
			bool has_damage{ };
			std::chrono::steady_clock::time_point computed{ }, last_throw{ };
		};

		std::vector<flight> in_flight;
		preview current;
		float gravity = 800.f, molotov_max_slope = std::cos( 45.f * std::numbers::pi_v<float> / 180.f );

		std::optional<math::vector3> local_input_angles( )
		{
			return read_input_angles( offsets.input.storage, offsets.input.layout );
		}
		bool pawn_entity( std::uintptr_t object )
		{
			return object && memory::safe_read<std::uintptr_t>( object ) == offsets.pawn_vtable;
		}
		bool passes_through( std::uintptr_t entity )
		{
			// CS grenades do not collide with player pawns; traces that stop on them fake bounces.
			return pawn_entity( entity );
		}

		std::pair<math::vector3, std::optional<trace_result>> hull_segment(
			const math::vector3& from, const math::vector3& to, const math::vector3& mins, const math::vector3& maxs,
			std::uintptr_t thrower, int sim_tick )
		{
			auto cursor = from;
			for ( auto pass = 0; pass < 16; ++pass )
			{
				const auto remainder = to - cursor;
				const auto length_sq = remainder.length_sqr( );
				if ( length_sq < 1.0e-10f ) return { to, std::nullopt };
				const auto skip = thrower && sim_tick < k_thrower_collision_skip_ticks ? thrower : 0;
				const auto trace = trace_hull( cursor, to, mins, maxs, skip, grenade_collision_mask, 4 );
				if ( !trace || trace->fraction >= 1.0f ) return { to, std::nullopt };
				if ( passes_through( trace->hit_entity ) )
				{
					const auto direction = remainder * ( 1.0f / std::sqrt( length_sq ) );
					cursor = trace->end + direction * k_pass_player_nudge;
					continue;
				}
				return { trace->end, trace };
			}
			return { cursor, std::nullopt };
		}

		math::vector3 clip_velocity( const math::vector3& velocity, const math::vector3& normal, float overbounce )
		{
			const auto backoff = velocity.dot( normal ) * overbounce;
			math::vector3 out{ velocity.x - normal.x * backoff, velocity.y - normal.y * backoff,
							   velocity.z - normal.z * backoff };
			if ( std::abs( out.x ) < .1f ) out.x = 0.f;
			if ( std::abs( out.y ) < .1f ) out.y = 0.f;
			if ( std::abs( out.z ) < .1f ) out.z = 0.f;
			return out;
		}
		struct sim_params {
			std::uint32_t weapon_hash{ };
			float detonate_time = 1.5f, velocity_threshold = .1f;
		};
		sim_params params_for( std::uint32_t weapon_hash )
		{
			sim_params result;
			result.weapon_hash = weapon_hash;
			switch ( weapon_hash )
			{
			case "weapon_molotov"_hash:
			case "weapon_incgrenade"_hash: result.detonate_time = 2.f; result.velocity_threshold = 0.f; break;
			case "weapon_decoy"_hash: result.detonate_time = 2.f; result.velocity_threshold = .2f; break;
			default: break;
			}
			return result;
		}
		bool should_detonate( const sim_params& params, const math::vector3& vel, int tick )
		{
			switch ( params.weapon_hash )
			{
			case "weapon_smokegrenade"_hash:
			case "weapon_decoy"_hash:
			{
				const auto speed_2d = std::sqrt( vel.x * vel.x + vel.y * vel.y );
				const auto check_ticks = static_cast<int>( .2f / cstypes::tick_interval );
				return speed_2d < params.velocity_threshold && ( tick % check_ticks ) == 0;
			}
			case "weapon_molotov"_hash:
			case "weapon_incgrenade"_hash: return static_cast<float>( tick ) * cstypes::tick_interval > params.detonate_time;
			case "weapon_flashbang"_hash:
			case "weapon_hegrenade"_hash:
				return static_cast<float>( tick - 8 ) * cstypes::tick_interval > params.detonate_time;
			default: return false;
			}
		}
		void resolve_collision( const sim_params& params, const trace_result& trace, math::vector3& pos,
								math::vector3& vel, std::uintptr_t thrower, int sim_tick, bool& detonated )
		{
			detonated = false;
			if ( params.weapon_hash == "weapon_molotov"_hash || params.weapon_hash == "weapon_incgrenade"_hash )
			{
				if ( trace.normal.z >= molotov_max_slope || vel.length_sqr( ) < k_stop_speed_sq )
				{
					detonated = true;
					vel = { };
					return;
				}
			}
			auto new_vel = clip_velocity( vel, trace.normal, 2.f );
			new_vel.x *= k_elasticity;
			new_vel.y *= k_elasticity;
			new_vel.z *= k_elasticity;
			if ( trace.hit_entity && !passes_through( trace.hit_entity ) )
			{
				const auto health = field<int>( trace.hit_entity, offsets.health );
				if ( health && *health > 0 && *health <= 100 && trace.fraction > k_player_hit_fraction_threshold &&
					 new_vel.length_sqr( ) > k_steep_bounce_speed_sq )
				{
					const auto dot = new_vel.normalized( ).dot( trace.normal );
					if ( dot > k_player_dampen_dot_threshold )
					{
						const auto dampen = ( 1.f - dot ) + .5f;
						new_vel.x *= dampen;
						new_vel.y *= dampen;
						new_vel.z *= dampen;
					}
				}
			}
			if ( trace.normal.z > k_steep_bounce_normal_z && new_vel.length_sqr( ) > k_steep_bounce_speed_sq )
			{
				const auto dot = new_vel.normalized( ).dot( trace.normal );
				if ( dot > .5f )
				{
					const auto dampen = 1.5f - dot;
					new_vel.x *= dampen;
					new_vel.y *= dampen;
					new_vel.z *= dampen;
				}
			}
			if ( new_vel.length_sqr( ) < k_stop_speed_sq ) { vel = { }; return; }
			vel = new_vel;
			const auto remaining = 1.f - trace.fraction;
			if ( remaining > 0.f )
			{
				const math::vector3 mins{ -k_hull_size, -k_hull_size, -k_hull_size },
					maxs{ k_hull_size, k_hull_size, k_hull_size };
				const auto slide_goal = pos + new_vel * ( remaining * cstypes::tick_interval );
				pos = hull_segment( pos, slide_goal, mins, maxs, thrower, sim_tick ).first;
			}
		}
		void simulate( const sim_params& params, const math::vector3& start, const math::vector3& velocity,
					   std::uintptr_t thrower, trajectory& out )
		{
			out.points.clear( );
			out.points.reserve( k_max_ticks / k_ticks_per_point );
			out.bounces.clear( );
			out.valid = false;
			out.end_tick = -1;
			auto pos = start;
			auto vel = velocity;
			auto bounce_count = 0, tick_timer = 0;
			for ( auto tick = 0; tick < k_max_ticks; ++tick )
			{
				if ( tick_timer == 0 ) out.points.push_back( pos );
				const auto gravity_step = gravity * k_gravity_scale * cstypes::tick_interval;
				const auto new_vel_z = vel.z - gravity_step;
				const math::vector3 move{ vel.x * cstypes::tick_interval, vel.y * cstypes::tick_interval,
										  ( vel.z + new_vel_z ) * .5f * cstypes::tick_interval };
				vel.z = new_vel_z;
				const math::vector3 mins{ -k_hull_size, -k_hull_size, -k_hull_size },
					maxs{ k_hull_size, k_hull_size, k_hull_size };
				auto [ travel_end, world_hit ] = hull_segment( pos, pos + move, mins, maxs, thrower, tick );
				pos = travel_end;
				auto hit = false, impact_detonate = false;
				if ( world_hit )
				{
					hit = true;
					resolve_collision( params, *world_hit, pos, vel, thrower, tick, impact_detonate );
					++bounce_count;
					out.bounces.push_back( pos );
				}
				const auto stopped =
					std::abs( vel.x ) < 20.f && std::abs( vel.y ) < 20.f && vel.length_sqr( ) < k_stop_speed_sq;
				if ( impact_detonate || should_detonate( params, vel, tick ) || bounce_count > k_max_bounces ||
					 stopped )
				{
					out.end_tick = tick;
					out.end_pos = pos;
					out.duration = static_cast<float>( tick ) * cstypes::tick_interval;
					break;
				}
				if ( hit || ++tick_timer >= k_ticks_per_point ) tick_timer = 0;
			}
			if ( !out.points.empty( ) && out.end_tick >= 0 && out.points.back( ).distance_sqr( out.end_pos ) > 1.f )
				out.points.push_back( out.end_pos );
			out.valid = out.end_tick >= 0;
		}

		std::uint32_t projectile_weapon_hash( std::uint32_t group )
		{
			switch ( group )
			{
			case 0: return "weapon_hegrenade"_hash;
			case 1: return "weapon_flashbang"_hash;
			case 2: return "weapon_smokegrenade"_hash;
			case 3: return "weapon_molotov"_hash;
			case 4: return "weapon_decoy"_hash;
			default: return 0;
			}
		}
		std::uint32_t weapon_name_hash( std::uintptr_t vdata )
		{
			const auto pointer = field<std::uintptr_t>( vdata, offsets.vdata_name ).value_or( 0 );
			if ( !pointer ) return 0;
			const auto name = memory::read_string( pointer, 64 );
			return name.empty( ) ? 0 : fnv1a::runtime_hash( name.c_str( ) );
		}
		bool grenade_weapon( std::uint32_t hash )
		{
			switch ( hash )
			{
			case "weapon_hegrenade"_hash:
			case "weapon_flashbang"_hash:
			case "weapon_smokegrenade"_hash:
			case "weapon_molotov"_hash:
			case "weapon_incgrenade"_hash:
			case "weapon_decoy"_hash: return true;
			default: return false;
			}
		}

		bool projectile_detonated( std::uintptr_t object, std::uint32_t group )
		{
			std::optional<int> tick;
			switch ( group )
			{
			case 0:
			case 1: tick = field<int>( object, offsets.explode_tick ); break;
			case 2: tick = field<int>( object, offsets.smoke_tick ); break;
			case 4: tick = field<int>( object, offsets.decoy_tick ); break;
			default: return false;
			}
			return tick && *tick > 0;
		}

		void compute_damage( const trajectory& traj, std::uint32_t weapon_hash, const entity_view& entities,
							 const local_player& local, std::uintptr_t local_pawn,
							 bool& has_damage )
		{
			has_damage = false;
			if ( !traj.valid || traj.end_tick < 0 || weapon_hash != "weapon_hegrenade"_hash ) return;
			constexpr float base_damage = 99.f, damage_radius = 350.f, sigma = 116.6f;
			const auto trace_start = traj.end_pos + math::vector3{ 0.f, 0.f, 1.f };
			for ( int index = 1; index <= 64; ++index )
			{
				const auto controller = entities.by_index( index );
				if ( !controller ||
					 memory::safe_read<std::uintptr_t>( controller->object ).value_or( 0 ) !=
						 offsets.controller_vtable )
					continue;
				if ( field<std::uint8_t>( controller->object, offsets.alive ) != std::optional<std::uint8_t>{ 1 } )
					continue;
				const auto pawn_handle = field<std::uint32_t>( controller->object, offsets.pawn_handle ).value_or( 0 );
				if ( !pawn_handle || pawn_handle == local.pawn_handle ) continue;
				const auto pawn = entities.by_handle( pawn_handle );
				if ( !pawn || pawn->object == local_pawn || !pawn_entity( pawn->object ) ) continue;
				const auto team = field<std::uint8_t>( pawn->object, offsets.team );
				if ( !team || !local.other_team( *team ) ) continue;
				const auto health = field<int>( pawn->object, offsets.health );
				if ( !health || *health <= 0 ) continue;
				const auto node = field<std::uintptr_t>( pawn->object, offsets.node ).value_or( 0 );
				if ( !node || field<std::uint8_t>( node, offsets.dormant ) != std::optional<std::uint8_t>{ 0 } )
					continue;
				const auto pawn_origin = field<math::vector3>( node, offsets.origin );
				if ( !pawn_origin || !finite( *pawn_origin ) ) continue;
				const auto center = *pawn_origin + math::vector3{ 0.f, 0.f, 36.f };
				const auto distance = center.distance( traj.end_pos );
				if ( distance > damage_radius ) continue;
				const auto trace = trace_line( trace_start, center, local_pawn, grenade_collision_mask, 4 );
				if ( !trace || !( trace->fraction >= .97f || trace->hit_entity == pawn->object ) ) continue;
				const auto falloff = std::exp( -( distance * distance ) / ( 2.f * sigma * sigma ) );
				auto adjusted = base_damage * falloff;
				const auto armor = field<int>( pawn->object, offsets.armor ).value_or( 0 );
				if ( armor > 0 )
				{
					constexpr auto ratio = 1.2f * .5f;
					const auto to_health = adjusted * ratio, to_armor = adjusted - to_health;
					adjusted = to_armor <= float( armor ) ? to_health : adjusted - float( armor );
				}
				if ( static_cast<int>( adjusted ) > 0 ) { has_damage = true; return; }
			}
		}

	} // namespace

	void poll_trajectory_bindings( )
	{
		if ( binding_state.load( std::memory_order_acquire ) ) return;
		const auto client = memory::find_module( "libclient.so" );
		if ( !client ) return;
		// Wait for ELF initialization and keep descriptors mapped during discovery.
		auto* hold = dlopen( client->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
		if ( !hold ) return;
		int expected = 0;
		if ( binding_state.compare_exchange_strong( expected, 1, std::memory_order_acq_rel ) )
		{
			try { binding_state.store( bind_trajectory_schema( client->base ) ? 2 : 3, std::memory_order_release ); }
			catch ( ... ) { binding_state.store( 3, std::memory_order_release ); dlclose( hold ); throw; }
		}
		dlclose( hold );
	}

	void update_trajectory( )
	{
		const auto local = latest_local_player( );
		const bool bound = binding_state.load( std::memory_order_acquire ) == 2;
		const auto entities = runtime_entities( );
		const auto& cfg = settings::g_misc.m_projectile_trajectory;
		if ( !cfg.enabled.value || !local || !local->alive( ) || local->in_cinematic || !bound || !entities ||
			 !tracing_bound( ) || !visual_camera.valid )
		{
			in_flight.clear( );
			current.traj.valid = false;
			return;
		}
		const auto& convars = latest_convars( );
		gravity = convars.gravity.value_or( 800.f );
		molotov_max_slope =
			std::cos( convars.molotov_max_slope.value_or( 45.f ) * std::numbers::pi_v<float> / 180.f );
		const auto local_pawn = entities->by_handle( local->pawn_handle );
		if ( !local_pawn || !pawn_entity( local_pawn->object ) ) return;
		const auto now = std::chrono::steady_clock::now( );

		// In-flight trajectories for own grenades, simulated once from networked initial velocity.
		std::unordered_set<std::uintptr_t> alive_objects;
		for ( const auto& entity : entities->records( ) )
		{
			const auto table = memory::safe_read<std::uintptr_t>( entity.object ).value_or( 0 );
			const auto& bindings = offsets.projectile_vtables;
			const auto binding = std::find( bindings.begin( ), bindings.end( ), table );
			if ( binding == bindings.end( ) ) continue;
			const auto group = static_cast<std::uint32_t>( binding - bindings.begin( ) );
			const auto weapon_hash = projectile_weapon_hash( group );
			if ( !weapon_hash ) continue;
			const auto thrower = field<std::uint32_t>( entity.object, offsets.thrower ).value_or( 0 );
			if ( thrower != local->pawn_handle ) { continue; }
			alive_objects.insert( entity.object );
			auto* existing = static_cast<flight*>( nullptr );
			for ( auto& entry : in_flight )
				if ( entry.object == entity.object )
				{
					existing = &entry;
					break;
				}
			if ( existing )
			{
				existing->seen = now;
				if ( !existing->detonated && projectile_detonated( entity.object, group ) )
				{
					existing->detonated = true;
					existing->detonated_at = now;
				}
				continue;
			}
			if ( projectile_detonated( entity.object, group ) ) continue;
			const auto initial_pos = field<math::vector3>( entity.object, offsets.initial_pos ),
					   initial_vel = field<math::vector3>( entity.object, offsets.initial_vel );
			if ( !initial_pos || !initial_vel || !finite( *initial_pos ) || !finite( *initial_vel ) ||
				 initial_vel->length_sqr( ) < 1.f )
			{

				continue;
			}
			const auto thrower_pawn =
				thrower ? entities->by_handle( thrower ) : std::optional<entity_record>{ };
			flight entry{ };
			entry.object = entity.object;
			entry.weapon_hash = weapon_hash;
			entry.thrower = thrower;
			entry.thrown = now;
			entry.seen = now;
			simulate( params_for( weapon_hash ), *initial_pos, *initial_vel,
					  thrower_pawn ? thrower_pawn->object : local_pawn->object, entry.traj );
			compute_damage( entry.traj, weapon_hash, *entities, *local, local_pawn->object,
							entry.has_damage );
			in_flight.push_back( std::move( entry ) );
		}
		for ( auto& entry : in_flight )
		{
			if ( entry.detonated || alive_objects.contains( entry.object ) ) continue;
			if ( std::chrono::duration<float>( now - entry.seen ).count( ) >= k_missing_grace )
			{
				entry.detonated = true;
				entry.detonated_at = now;
			}
		}
		std::erase_if( in_flight,
					   [ & ]( const flight& entry ) {
						   return entry.detonated &&
								  std::chrono::duration<float>( now - entry.detonated_at ).count( ) >
									  k_fade_duration &&
								  !alive_objects.contains( entry.object );
					   } );

		// Held-grenade preview from the active weapon.
		const auto services = field<std::uintptr_t>( local_pawn->object, offsets.services ).value_or( 0 );
		const auto weapon_handle = field<std::uint32_t>( services, offsets.active_weapon ).value_or( 0 );
		const auto weapon = weapon_handle ? entities->by_handle( weapon_handle ) : std::optional<entity_record>{ };
		if ( !weapon )
		{
			current.traj.valid = false;
			return;
		}
		const auto vdata = field<std::uintptr_t>( weapon->object, offsets.data ).value_or( 0 );
		const auto type = vdata ? field<std::uint32_t>( vdata, offsets.vdata_type ) : std::nullopt;
		if ( !vdata || !type || *type != 9 ) { current.traj.valid = false; return; } // 9 = grenade
		const auto weapon_hash = weapon_name_hash( vdata );
		if ( !grenade_weapon( weapon_hash ) ) { current.traj.valid = false; return; }
		const auto throw_velocity = field<float>( vdata, offsets.vdata_throw );

		std::optional<float> raw_strength = 1.f;
		const auto pin = field<std::uint8_t>( weapon->object, offsets.pin ).value_or( 0 );
		const auto throw_time = field<float>( weapon->object, offsets.throw_time ).value_or( 0.f );
		if ( pin || throw_time > 0.f )
		{
			raw_strength = field<float>( weapon->object, offsets.strength );
			current.last_throw = now;
		}
		else if ( std::chrono::duration<float>( now - current.last_throw ).count( ) < k_throw_cooldown )
		{
			// Just released: suppress the held preview while the thrown trajectory takes over.
			current.traj.valid = false;
			return;
		}

		auto angles = local_input_angles( );
		if ( !angles ) { return; }
		if ( angles->x > 90.f ) angles->x -= 360.f;
		else if ( angles->x < -90.f ) angles->x += 360.f;
		if ( ( raw_strength && !std::isfinite( *raw_strength ) ) ||
			 ( throw_velocity && !std::isfinite( *throw_velocity ) ) )
		{
			current.traj.valid = false;
			return;
		}
		auto strength = std::clamp( raw_strength.value_or( 0.f ), 0.f, 1.f );
		if ( std::abs( strength - .5f ) <= .1f ) strength = .5f;
		auto eye = read_eye_position( *local_pawn );
		if ( !eye ) { return; }
		eye->z += strength * 12.f - 12.f;
		const auto velocity = field<math::vector3>( local_pawn->object, offsets.velocity );
		if ( !velocity || !finite( *velocity ) ) { return; }

		// Re-simulate at a bounded cadence; the last trajectory stays valid between runs.
		if ( std::chrono::duration<float>( now - current.computed ).count( ) < k_min_preview_interval )
			return;
		current.computed = now;

		namespace straight_throw = features::misc::straight_throw;
		std::optional<math::vector3> predicted;
		if ( cfg.straight_throw.value && raw_strength && *raw_strength >= 0.f && *raw_strength <= 1.f &&
			 throw_velocity && *throw_velocity > 0.f && *throw_velocity <= 10000.f )
		{
			predicted = straight_throw_preview_velocity( local->identity( ), weapon_handle, local_pawn->object,
														 angles->y, *velocity );
		}
		const auto launch = straight_throw::preview_launch( *angles, *velocity, strength,
			std::clamp( throw_velocity.value_or( 0.f ), 1.f, 10000.f ), predicted );
		const auto& forward = launch.direction;
		const math::vector3 mins{ -k_hull_size, -k_hull_size, -k_hull_size },
			maxs{ k_hull_size, k_hull_size, k_hull_size };
		const auto setup_trace =
			trace_hull( *eye, *eye + forward * k_forward_offset, mins, maxs, local_pawn->object,
						grenade_collision_mask, 4 );
		if ( !setup_trace ) { current.traj.valid = false; return; }
		const auto origin = setup_trace->end - forward * k_pull_back;
		const auto params = params_for( weapon_hash );
		simulate( params, origin, launch.velocity, local_pawn->object, current.traj );
		compute_damage( current.traj, weapon_hash, *entities, *local, local_pawn->object,
						current.has_damage );
	}

	void draw_trajectory( xdraw::draw_list& list )
	{
		const auto& cfg = settings::g_misc.m_projectile_trajectory;
		const auto now = std::chrono::steady_clock::now( );
		const auto render = [ & ]( const trajectory& traj, float alpha, bool thrown, bool has_damage ) {
			if ( !traj.valid || traj.points.size( ) < 2 ) return;
			const auto color =
				thrown ? ( has_damage ? cfg.will_deal_damage_thrown_color : cfg.thrown_color )
					   : ( has_damage ? cfg.will_deal_damage_held_color : cfg.held_color );
			std::vector<float> points;
			std::vector<xdraw::color> colors;
			points.reserve( traj.points.size( ) * 2 );
			colors.reserve( traj.points.size( ) );
			for ( std::size_t i = 0; i < traj.points.size( ); ++i )
			{
				const auto screen = visual_camera.project( traj.points[ i ] );
				if ( !camera_frame::projection_valid( screen ) )
				{
					points.push_back( std::numeric_limits<float>::quiet_NaN( ) );
					points.push_back( std::numeric_limits<float>::quiet_NaN( ) );
					colors.push_back( { 0, 0, 0, 0 } );
					continue;
				}
				const auto t = float( i ) / float( traj.points.size( ) - 1 );
				const auto fade = alpha * ( 1.f - t * .6f );
				points.push_back( screen.x );
				points.push_back( screen.y );
				colors.push_back( { color.value.r, color.value.g, color.value.b,
									std::uint8_t( float( color.value.a ) * fade ) } );
			}
			const auto flush = [ & ]( xdraw::draw_list& target, const std::vector<xdraw::color>& segment_colors,
									 float thickness ) {
				std::vector<float> run_points;
				std::vector<xdraw::color> run_colors;
				for ( std::size_t i = 0; i < segment_colors.size( ); ++i )
				{
					const auto px = points[ i * 2 ], py = points[ i * 2 + 1 ];
					if ( std::isnan( px ) )
					{
						if ( run_points.size( ) >= 4 ) target.polyline_gradient( run_points, run_colors, false, thickness );
						run_points.clear( );
						run_colors.clear( );
						continue;
					}
					run_points.push_back( px );
					run_points.push_back( py );
					run_colors.push_back( segment_colors[ i ] );
				}
				if ( run_points.size( ) >= 4 ) target.polyline_gradient( run_points, run_colors, false, thickness );
									 };
			if ( cfg.glow.value && alpha > 0.f )
			{
				auto& glow = xdraw::get_glow( xdraw::layer::middle );
				std::vector<xdraw::color> glow_colors;
				glow_colors.reserve( colors.size( ) );
				const auto strength = std::clamp( cfg.glow_strength.value, 0.f, 1.f );
				for ( const auto& c : colors )
					glow_colors.push_back( { c.r, c.g, c.b, std::uint8_t( float( c.a ) * strength ) } );
				flush( glow, glow_colors, 2.5f );
			}
			flush( list, colors, 1.5f );
			if ( traj.end_tick >= 0 )
			{
				const auto screen = visual_camera.project( traj.end_pos );
				if ( camera_frame::projection_valid( screen ) )
				{
					list.circle_filled( screen.x, screen.y, 3.5f,
										{ 0, 0, 0, std::uint8_t( 200.f * alpha ) }, 16 );
					list.circle_filled( screen.x, screen.y, 2.5f,
										{ color.value.r, color.value.g, color.value.b,
										  std::uint8_t( float( color.value.a ) * alpha ) },
										16 );
				}
			}
		};
		for ( auto& entry : in_flight )
		{
			if ( !entry.traj.valid ) continue;
			if ( !entry.detonated &&
				 std::chrono::duration<float>( now - entry.thrown ).count( ) >= entry.traj.duration )
			{
				entry.detonated = true;
				entry.detonated_at = now;
			}
			auto alpha = 1.f;
			if ( entry.detonated )
			{
				alpha = std::clamp(
					1.f - std::chrono::duration<float>( now - entry.detonated_at ).count( ) / k_fade_duration, 0.f,
					1.f );
			}
			if ( alpha > 0.f )
			{
				render( entry.traj, alpha, true, entry.has_damage );
			}
		}
		if ( current.traj.valid )
		{
			render( current.traj, 1.f, false, current.has_damage );
		}
	}

	bool trajectory_active( )
	{
		return settings::g_misc.m_projectile_trajectory.enabled.value;
	}
} // namespace velocity::game
