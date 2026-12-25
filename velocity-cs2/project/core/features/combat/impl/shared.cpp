
// ================================================================================
// -----------------[ TELEGRAM SOURCE ]-----------------
// * BOT:     t.me/imguisource_bot
// * CHANNEL: t.me/ImGui_Source_FIXNEY (ImGui Source)
// * CH 2:    t.me/il2cpp_src (shit src 🧨)
// -----------------------------------------------------
// ================================================================================

#include <core/features/combat/combat.hpp>
#include <core/features/combat/accuracy.hpp>
#include <core/features/combat/nospread.hpp>
#include <core/features/esp/player/history_pose.hpp>
#include <core/features/combat/history_timing.hpp>
#include <core/features/esp/player/history_settings.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/prediction.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/math/math.hpp>
#include <utilities/cstypes.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace features::combat {
	using velocity::game::combat_offset;

	namespace {
		math::vector2 cached_spread( int seed, float accuracy, float spread, float recoil, int item, int bullets, int mode )
		{
			struct sample_cache {
				float accuracy{}, spread{}, recoil{}; int item{}, bullets{}, mode{};
				std::array<math::vector2, 256> samples{};
				std::array<bool, 256> valid{};
			};
			static thread_local sample_cache cache;
			if ( cache.accuracy != accuracy || cache.spread != spread || cache.recoil != recoil ||
				cache.item != item || cache.bullets != bullets || cache.mode != mode )
			{
				cache.accuracy = accuracy; cache.spread = spread; cache.recoil = recoil;
				cache.item = item; cache.bullets = bullets; cache.mode = mode; cache.valid.fill( false );
			}
			if ( seed >= 0 && seed < 256 && cache.valid[ seed ] ) return cache.samples[ seed ];
			const auto value = velocity::game::native_calculate_spread( seed, accuracy, spread, recoil, item, bullets, mode ).value_or( math::vector2{ INFINITY, INFINITY } );
			if ( seed >= 0 && seed < 256 && std::isfinite( value.x ) && std::isfinite( value.y ) )
				{ cache.samples[ seed ] = value; cache.valid[ seed ] = true; }
			return value;
		}
		std::optional<velocity::game::trace_result> surface_exit( const velocity::game::trace_backend& backend, const velocity::game::trace_result& entry, const math::vector3& direction, std::uintptr_t skip, std::uint64_t mask, std::uint8_t layer )
		{
			velocity::game::trace_line_batch batch;
			const bool batch_ready = velocity::game::prepare_trace_line_batch( batch, backend, skip, mask, layer );
			for ( float distance = 4; distance <= 90; distance += 4 ) {
				const auto start = entry.end + direction * distance, end = entry.end - direction * .03125f;
				const auto reverse = batch_ready ? velocity::game::execute_trace_line_batch( batch, start, end ) : velocity::game::execute_trace( backend, {}, start, end, skip, mask, layer );
				if ( !reverse || reverse->all_solid || !reverse->hit || reverse->fraction <= .001f || reverse->normal.dot( direction ) <= 0 ) continue;
				if ( ( reverse->end - entry.end ).length_sqr( ) <= .0001f ) continue;
				return reverse;
			}
			return {};
		}
	}
	std::optional<float> shared::penetration::trace_damage( const math::vector3& start, const math::vector3& end, std::uintptr_t skip, std::uintptr_t target, bool& penetrated, std::uint64_t mask, std::uint8_t layer, const run_context* context, int hitgroup, float minimum_damage, int local_team, const math::vector3* target_point, velocity::game::trace_line_batch* line_batch ) const
	{
		penetrated = false;
		const auto delta = end - start;
		const auto distance = delta.length( );
		if ( !std::isfinite( distance ) || distance <= .001f || distance > m_weapon_data.range || m_weapon_data.damage <= 0 || m_weapon_data.range_modifier <= 0 || m_weapon_data.range_modifier > 1 ) return {};
		const auto backend = context && context->native_trace ? std::optional{ context->native_trace->backend } : velocity::game::acquire_trace_backend( );
		if ( !backend ) return {};
		const auto direction = delta / distance;
		const bool use_minimum = context && std::isfinite(minimum_damage) && minimum_damage > 0.f &&
			std::isfinite(context->armor_ratio) && context->armor_ratio >= 0.f && context->armor_ratio <= 2.f &&
			std::isfinite(context->headshot_multiplier) && context->headshot_multiplier >= 0.f &&
			std::isfinite(context->scales.ct_head) && context->scales.ct_head >= 0.f && std::isfinite(context->scales.t_head) && context->scales.t_head >= 0.f &&
			std::isfinite(context->scales.ct_body) && context->scales.ct_body >= 0.f && std::isfinite(context->scales.t_body) && context->scales.t_body >= 0.f;
		const auto meets_minimum = [&](float raw) {
			if (!use_minimum) return true;
			scale_damage(hitgroup, context->target_armor, context->has_helmet, context->target_team, context->armor_ratio, context->headshot_multiplier, context->scales, raw);
			return !std::isfinite(raw) || raw >= minimum_damage;
		};
		if (!meets_minimum(m_weapon_data.damage)) return {};
		auto current = start;
		auto damage = m_weapon_data.damage;
		for ( int remaining = 4; remaining >= 0; --remaining )
		{
			const auto trace = line_batch
				? velocity::game::execute_trace_line_batch( *line_batch, current, end )
				: velocity::game::execute_trace( *backend, {}, current, end, skip, mask, layer );
			if ( !trace ) return {};
			if ( trace->all_solid ) return {};
			damage *= std::pow( m_weapon_data.range_modifier, ( trace->end - current ).length( ) / 500.f );
			// Further travel and penetration cannot increase the remaining damage.
			if ( !meets_minimum(damage) ) return {};
			// A world hit immediately before the intended hitbox is still an
			// obstruction, especially at thin wall edges.
			if ( !trace->hit || ( target && trace->hit_entity == target ) )
				return damage >= 1 ? std::optional{ damage } : std::nullopt;
			if ( !remaining || m_weapon_data.penetration <= 0 || ( trace->end - start ).length( ) > 3000 ) return {};
			if ( context && context->require_native_penetration && ( !context->record || !context->record->current_pose || !context->record->pawn_handle || !target || !context->native_trace ) )
			{
				return {};
			}

			// The Windows implementation asks the engine to evaluate all surfaces.
			// Use the same path for live poses, retaining the final native fire gate;
			// historical poses are not installed in the native collision model.
			if ( !penetrated && context && context->record && context->record->current_pose && context->record->pawn_handle && target )
			{
				const auto native = velocity::game::observe_native_bullet( -1, start, end + direction * std::min( 8.f, m_weapon_data.range - distance ), skip, context->record->pawn_handle,
						local_team, m_weapon_data.damage, m_weapon_data.penetration, m_weapon_data.range_modifier, m_weapon_data.range, context->native_trace ? &*context->native_trace : nullptr );
				if ( native && native->status == 1 ) return {};
				if ( native && native->status == 0 )
				{
					if ( !native->matches_hit( hitgroup, true ) ) return {};
					if ( !meets_minimum( native->damage ) ) return {};
					penetrated = true;
					return native->damage;
				}
			}
			if ( context && context->require_native_penetration ) return {};

			const auto entry = velocity::game::read_ballistic_surface( trace->surface );
			if ( !entry ) return {};
			// This is already a hard rejection after exit discovery; reject before
			// the reverse-ray search when the entry alone is impenetrable.
			if ( entry->penetration < .1f ) return {};
			const auto exit = surface_exit( *backend, *trace, direction, skip, mask, layer );
			const auto leaving = exit ? velocity::game::read_ballistic_surface( exit->surface ) : std::nullopt;
			if ( !exit ) return {};
			if ( !leaving ) return {};
			if ( entry->penetration < .1f || leaving->penetration < .1f ) return {};
			auto modifier = ( entry->penetration + leaving->penetration ) * .5f;
			auto damage_modifier = entry->damage;
			if ( entry->material == 'Y' || entry->material == 'G' ) { modifier = 3; damage_modifier = .05f; }
			else if ( entry->material == leaving->material )
			{
				if ( entry->material == 'W' || entry->material == 'U' ) modifier = 3;
				else if ( entry->material == 'L' ) modifier = 2;
			}
			const auto thickness = ( exit->end - trace->end ).length_sqr( );
			const auto lost = std::max( 0.f, damage * damage_modifier + 3.75f / m_weapon_data.penetration * ( 3.f / modifier ) + thickness / ( 24.f * modifier ) );
			if ( !std::isfinite( lost ) || lost >= damage ) return {};
			damage -= lost;
			damage *= std::pow( m_weapon_data.range_modifier, std::sqrt( thickness ) / 500.f );
			if ( !meets_minimum(damage) ) return {};
			current = exit->end + direction * .03125f;
			if ( ( current - start ).dot( direction ) >= distance ) return {};
			penetrated = true;
		}
		return {};
	}

	void shared::penetration::prepare( std::uintptr_t weapon_vdata, std::uintptr_t weapon )
	{
		m_weapon_data = {};
		if ( !weapon_vdata || !weapon )
		{
			return;
		}

		m_weapon_data = weapon_data{
			.damage = static_cast<float>( memory::safe_read<int>( weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_nDamage" } ) ).value_or( 0 ) ),
			.penetration = memory::safe_read<float>( weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flPenetration" } ) ).value_or( 0.0f ),
			.range_modifier = memory::safe_read<float>( weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flRangeModifier" } ) ).value_or( 0.0f ),
			.range = memory::safe_read<float>( weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flRange" } ) ).value_or( 0.0f ),
			.armor_ratio = memory::safe_read<float>( weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flArmorRatio" } ) ).value_or( 0.0f ),
			.headshot_multiplier = memory::safe_read<float>( weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flHeadshotMultiplier" } ) ).value_or( 0.0f )
		};
	}

	shared::penetration::run_context shared::penetration::prepare_target( std::uintptr_t target_pawn, lagcomp::record* record ) const
	{
		run_context ctx{ };
		ctx.target_pawn = target_pawn;
		ctx.record = record;

		if ( record && record->game_scene_node )
		{
			ctx.hitboxes = velocity::game::query_hitboxes( record->game_scene_node );
		}
		else if ( target_pawn )
		{
			const auto scene = memory::safe_read<std::uintptr_t>( target_pawn + combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) ).value_or( 0 );
			if ( scene )
			{
				ctx.hitboxes = velocity::game::query_hitboxes( scene );
			}
		}

		ctx.target_armor = memory::safe_read<int>( target_pawn + combat_offset( { "C_CSPlayerPawn", "m_ArmorValue" } ) ).value_or( 0 );
		ctx.target_team = memory::safe_read<std::uint8_t>( target_pawn + combat_offset( { "C_BaseEntity", "m_iTeamNum" } ) ).value_or( 0 );

		if ( ctx.target_armor > 0 )
		{
			const auto services = memory::safe_read<std::uintptr_t>( target_pawn + combat_offset( { "C_BasePlayerPawn", "m_pItemServices" } ) ).value_or( 0 );
			if ( services )
			{
				ctx.has_helmet = memory::safe_read<bool>( services + combat_offset( { "CCSPlayer_ItemServices", "m_bHasHelmet" } ) ).value_or( false );
			}
		}

		const auto& convars = velocity::game::latest_convars( );
		ctx.scales = damage_scales{
			.ct_head = convars.damage_scale_ct_head.value_or( 1.0f ),
			.t_head = convars.damage_scale_t_head.value_or( 1.0f ),
			.ct_body = convars.damage_scale_ct_body.value_or( 1.0f ),
			.t_body = convars.damage_scale_t_body.value_or( 1.0f )
		};

		ctx.armor_ratio = m_weapon_data.armor_ratio;
		ctx.headshot_multiplier = m_weapon_data.headshot_multiplier;

		return ctx;
	}

	bool shared::penetration::run( const math::vector3& start, const math::vector3& end, const run_context& ctx, std::uintptr_t local_pawn, int local_team, result& out, std::uint64_t mask, std::uint8_t layer, float minimum_damage, int required_hitgroup, velocity::game::trace_line_batch* line_batch ) const
	{
		out = {};
		if ( m_weapon_data.damage <= 0.0f )
		{
			return false;
		}

		const auto delta = end - start;
		const auto distance = delta.length( );
		if ( distance <= 0.001f || distance > m_weapon_data.range )
		{
			return false;
		}


		int actual_hitbox = -1;
		float closest_hitbox_fraction = 1.0f;

		if ( ctx.record && ctx.hitboxes.count > 0 )
		{
			for ( const auto& hitbox : ctx.hitboxes )
			{
				if ( hitbox.bone < 0 || hitbox.bone >= ctx.record->bone_count )
				{
					continue;
				}

				auto bone = ctx.record->bones[ hitbox.bone ];
				if ( !plausible_hitbox_bone( ctx.record->origin, bone.position ) ) continue;
				if ( hitbox.translation_only ) bone.rotation = {};
				float fraction = 1.0f;
				bool intersects = false;

				if ( hitbox.radius > 0.001f )
				{
					const auto capsule_start = bone.rotation.rotate_vector( hitbox.mins ) + bone.position;
					const auto capsule_end = bone.rotation.rotate_vector( hitbox.maxs ) + bone.position;
					intersects = g_shared.ray_vs_capsule( start, delta, capsule_start, capsule_end, hitbox.radius, fraction );
				}
				else
				{
					auto inverse = bone.rotation;
					inverse.x = -inverse.x;
					inverse.y = -inverse.y;
					inverse.z = -inverse.z;

					const auto local_origin = inverse.rotate_vector( start - bone.position );
					const auto local_delta = inverse.rotate_vector( delta );
					float entry = 0.0f;
					float exit = 1.0f;

					const auto intersect_axis = [ & ]( float origin_comp, float delta_comp, float min_comp, float max_comp ) {
						if ( std::fabs( delta_comp ) < 1.0e-8f )
						{
							return origin_comp >= min_comp && origin_comp <= max_comp;
						}
						auto first = ( min_comp - origin_comp ) / delta_comp;
						auto second = ( max_comp - origin_comp ) / delta_comp;
						if ( first > second ) std::swap( first, second );
						entry = std::max( entry, first );
						exit = std::min( exit, second );
						return entry <= exit;
					};

					intersects = intersect_axis( local_origin.x, local_delta.x, hitbox.mins.x, hitbox.maxs.x ) &&
								 intersect_axis( local_origin.y, local_delta.y, hitbox.mins.y, hitbox.maxs.y ) &&
								 intersect_axis( local_origin.z, local_delta.z, hitbox.mins.z, hitbox.maxs.z );
					fraction = entry;
				}

				if ( intersects && fraction < closest_hitbox_fraction )
				{
					closest_hitbox_fraction = fraction;
					actual_hitbox = hitbox.index;
				}
			}
		}

		if ( actual_hitbox < 0 )
		{
			return false;
		}

		const auto hitgroup = velocity::game::hitgroup_from_hitbox( actual_hitbox );
		if ( required_hitgroup >= 0 && hitgroup != required_hitgroup )
		{
			return false;
		}

		const auto intercept = start + delta * std::min( 1.f, closest_hitbox_fraction + .03125f / distance );
		const auto damage = this->trace_damage( start, intercept, local_pawn, ctx.target_pawn, out.penetrated, mask, layer, &ctx, hitgroup, minimum_damage, local_team, &end, line_batch );
		if ( !damage ) { out.penetrated = false; return false; }
		const auto current_damage = *damage;

		out.hitbox = actual_hitbox;
		out.hitgroup = hitgroup;
		out.damage = current_damage;

		scale_damage( out.hitgroup, ctx.target_armor, ctx.has_helmet, ctx.target_team,
					  ctx.armor_ratio, ctx.headshot_multiplier, ctx.scales, out.damage );

		if ( !std::isfinite( out.damage ) || out.damage <= 0.f ) return false;
		return true;
	}

	bool shared::penetration::can( const math::vector3& start, const math::vector3& direction, float& out_damage, const velocity::game::local_player& local ) const
	{
		out_damage = 0;
		const auto entities = velocity::game::runtime_entities( );
		const auto pawn = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		if ( !pawn || m_weapon_data.damage <= 0 || m_weapon_data.penetration <= 0 ) return false;
		const auto ray = direction.normalized( );
		const auto trace = velocity::game::trace_line( start, start + ray * m_weapon_data.range, pawn->object, 0x1c3003 );
		if ( !trace || !trace->hit || trace->all_solid ) return false;
		const auto end = trace->end + ray * std::min( 96.f, m_weapon_data.range - ( trace->end - start ).length( ) );
		bool penetrated{};
		const auto damage = this->trace_damage( start, end, pawn->object, 0, penetrated );
		if ( !damage || !penetrated ) return false;
		out_damage = *damage;
		return true;
	}

	float shared::penetration::scale_native_damage( float damage, int hitgroup, const run_context& context ) const
	{
		if ( !std::isfinite(damage) || damage < 0.f ) return 0.f;
		scale_damage( hitgroup, context.target_armor, context.has_helmet, context.target_team,
			context.armor_ratio, context.headshot_multiplier, context.scales, damage );
		return std::isfinite(damage) && damage >= 0.f ? damage : 0.f;
	}

	float shared::penetration::get_max_damage( int hitgroup, int target_armor, bool has_helmet, int target_team ) const
	{
		if ( m_weapon_data.damage <= 0.0f )
		{
			return 0.0f;
		}

		const auto& convars = velocity::game::latest_convars( );
		damage_scales scales{ convars.damage_scale_ct_head.value_or( 1.f ), convars.damage_scale_t_head.value_or( 1.f ),
			convars.damage_scale_ct_body.value_or( 1.f ), convars.damage_scale_t_body.value_or( 1.f ) };
		auto damage = m_weapon_data.damage;
		scale_damage( hitgroup, target_armor, has_helmet, target_team, m_weapon_data.armor_ratio,
					  m_weapon_data.headshot_multiplier, scales, damage );
		return damage;
	}

	void shared::penetration::scale_damage( int hitgroup, int armor, bool has_helmet, int team, float armor_ratio,
										   float headshot_multiplier, const damage_scales& scales, float& damage ) const
	{
		const bool is_ct = ( team == 3 );
		const float head_scale = is_ct ? scales.ct_head : scales.t_head;
		const float body_scale = is_ct ? scales.ct_body : scales.t_body;

		switch ( hitgroup )
		{
		case 1:
			damage *= ( headshot_multiplier > 0.0f ? headshot_multiplier : 4.0f ) * head_scale;
			break;
		case 2:
		case 4:
		case 5:
		case 8:
			damage *= body_scale;
			break;
		case 3:
			damage *= 1.25f * body_scale;
			break;
		case 6:
		case 7:
			damage *= 0.75f * body_scale;
			break;
		default:
			break;
		}

		const bool is_head = ( hitgroup == 1 );
		const bool is_armored = ( hitgroup >= 1 && hitgroup <= 5 ) || ( hitgroup == 8 );

		if ( armor <= 0 || !is_armored || ( is_head && !has_helmet ) )
		{
			damage = std::floor( damage );
			return;
		}

		constexpr float armor_bonus = 0.5f;
		const float armor_ratio_scaled = armor_ratio * 0.5f;

		float damage_to_health = damage * armor_ratio_scaled;
		float damage_to_armor = ( damage - damage_to_health ) * armor_bonus;

		if ( damage_to_armor > static_cast<float>( armor ) )
		{
			damage_to_health = damage - ( static_cast<float>( armor ) / armor_bonus );
		}

		damage = std::floor( damage_to_health );
	}

	bool shared::lagcomp::record::setup( std::uintptr_t pawn_addr )
	{
		valid = false;
		current_pose = false;
		pawn = pawn_addr;
		if ( !pawn ) return false;

		const auto bindings = velocity::game::current_player_bindings( );
		if ( !bindings || memory::safe_read<std::uintptr_t>( pawn ) != bindings->pawn_vtable ) return false;
		const auto time_offset = combat_offset( { "C_BaseEntity", "m_flSimulationTime" } );
		const auto initial_time = memory::safe_read<float>( pawn + time_offset );
		if ( !initial_time || !std::isfinite( *initial_time ) || *initial_time <= 0.f ) return false;

		game_scene_node = memory::safe_read<std::uintptr_t>( pawn + combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) ).value_or( 0 );
		if ( !game_scene_node || memory::safe_read<std::uint8_t>( game_scene_node + combat_offset( { "CGameSceneNode", "m_bDormant" } ) ) != 0 ) return false;

		if ( bindings->bones.cache && bindings->bones.stride >= sizeof( math::vector3 ) )
		{
			bone_cache = memory::safe_read<std::uintptr_t>( game_scene_node + bindings->bones.cache ).value_or( 0 );
			const auto raw_count = memory::safe_read<std::uint16_t>( game_scene_node + bindings->bones.count ).value_or( 0 );
			bone_count = std::clamp<int>( raw_count, 0, 128 );

			if ( !bone_cache || bone_count <= 0 || bindings->bones.position != offsetof( velocity::game::bone_data, position ) || bindings->bones.stride != sizeof( velocity::game::bone_data ) ) return false;
			if ( !memory::copy_read( bone_cache, bones, bone_count * sizeof( bones[ 0 ] ) ) || memory::safe_read<std::uintptr_t>( game_scene_node + bindings->bones.cache ) != bone_cache || memory::safe_read<std::uint16_t>( game_scene_node + bindings->bones.count ) != raw_count ) return false;
			for ( int i = 0; i < bone_count; ++i )
			{
				const auto& pose = bones[ i ];
				const auto norm = pose.rotation.x * pose.rotation.x + pose.rotation.y * pose.rotation.y + pose.rotation.z * pose.rotation.z + pose.rotation.w * pose.rotation.w;
				if ( !std::isfinite( pose.position.x ) || !std::isfinite( pose.position.y ) || !std::isfinite( pose.position.z ) || !std::isfinite( norm ) || norm < .9f || norm > 1.1f ) return false;
			}
		}

		const auto read_origin = memory::safe_read<math::vector3>( game_scene_node + combat_offset( { "CGameSceneNode", "m_vecAbsOrigin" } ) );
		const auto read_rotation = memory::safe_read<math::vector3>( game_scene_node + combat_offset( { "CGameSceneNode", "m_angAbsRotation" } ) );
		const auto read_velocity = memory::safe_read<math::vector3>( pawn + combat_offset( { "C_BaseEntity", "m_vecVelocity" } ) );
		const auto read_flags = memory::safe_read<std::uint32_t>( pawn + combat_offset( { "C_BaseEntity", "m_fFlags" } ) );
		const auto read_time = memory::safe_read<float>( pawn + time_offset );
		if ( !read_origin || !read_rotation || !read_velocity || !read_flags || !read_time ||
			 *read_time != *initial_time || !finite_vector( *read_origin ) || !finite_vector( *read_rotation ) ||
			 !finite_vector( *read_velocity ) || memory::safe_read<std::uintptr_t>( pawn ) != bindings->pawn_vtable ) return false;
		origin = *read_origin; rotation = *read_rotation; velocity = *read_velocity;
		flags = *read_flags; simulation_time = *read_time;

		if ( !std::isfinite( origin.x ) || !std::isfinite( origin.y ) || !std::isfinite( origin.z ) || !std::isfinite( simulation_time ) || simulation_time <= 0.0f ||
			 memory::safe_read<std::uintptr_t>( pawn + combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) ) != game_scene_node ||
			 memory::safe_read<std::uint8_t>( game_scene_node + combat_offset( { "CGameSceneNode", "m_bDormant" } ) ) != 0 ) return false;

		tick = static_cast<int>( std::round( simulation_time / 0.015625f ) );
		valid = true;
		return true;
	}

	bool shared::lagcomp::record::is_valid( ) const
	{
		return valid && ( current_pose || lagcomp::is_time_valid( simulation_time ) );
	}

	bool shared::lagcomp::is_time_valid( float sim_time )
	{
		if ( !std::isfinite( sim_time ) || sim_time <= 0.0f ) return false;
		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->current_time ) return false;

		const float current_time = *local->current_time;
		const float limit_sec = static_cast<float>( features::combat::automatic_history_ms( ) ) / 1000.0f;
		const float delta = current_time - sim_time;

		return delta >= -0.015625f && delta <= limit_sec;
	}

	void shared::lagcomp::record::apply( )
	{
		if ( !valid || is_applied || !bone_cache ) return;
		const auto bindings = velocity::game::current_player_bindings( );
		if ( !bindings || bindings->bones.stride != sizeof( velocity::game::bone_data ) ) return;
		const int count = std::min( bone_count, 128 );
		if ( count <= 0 ) return;
		if ( !memory::copy_read( bone_cache, bones_backup, count * sizeof( bones_backup[ 0 ] ) ) ) return;
		( void )memory::copy_write( bone_cache, bones, count * sizeof( bones[ 0 ] ) );
		is_applied = true;
	}

	void shared::lagcomp::record::restore( )
	{
		if ( !valid || !is_applied || !bone_cache ) return;
		const auto bindings = velocity::game::current_player_bindings( );
		if ( !bindings || bindings->bones.stride != sizeof( velocity::game::bone_data ) ) return;
		const int count = std::min( bone_count, 128 );
		if ( count > 0 )
		{
			( void )memory::copy_write( bone_cache, bones_backup, count * sizeof( bones_backup[ 0 ] ) );
		}
		is_applied = false;
	}

	void shared::lagcomp::run( )
	{
		if ( !velocity::game::combat_bindings_ready( ) ) return;

		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->alive( ) )
		{
			m_records.clear( );
			return;
		}

		const auto entities = velocity::game::runtime_entities( );
		if ( !entities || !entities->valid( ) )
		{
			return;
		}

		const auto bindings = velocity::game::current_player_bindings( );
		if ( !bindings )
		{
			return;
		}

		std::vector<velocity::game::entity_record> active;
		for ( int index = 1; index <= 64; ++index )
		{
			const auto controller = entities->by_index( index );
			if ( !controller ) continue;
			const auto& r = *controller;
			if ( !r.object || r.handle == local->controller_handle )
			{
				continue;
			}
			if ( memory::safe_read<std::uintptr_t>( r.object ) != bindings->controller_vtable ) continue;
			const auto pawn_handle = memory::safe_read<std::uint32_t>( r.object + bindings->pawn_handle );
			const auto pawn = pawn_handle ? entities->by_handle( *pawn_handle ) : std::nullopt;
			if ( !pawn || memory::safe_read<std::uintptr_t>( pawn->object ) != bindings->pawn_vtable ) continue;
			// More than one controller may temporarily reference the viewed pawn
			// during reconnects or observer transitions. Never record that pawn
			// as an opponent, even if its controller is not the local one.
			if ( pawn->handle == local->pawn_handle || pawn->handle == local->view_pawn( ) ) continue;
			const auto health = memory::safe_read<int>( pawn->object + bindings->health );
			const auto life = memory::safe_read<std::uint8_t>( pawn->object + bindings->life );
			const auto team = memory::safe_read<std::uint8_t>( pawn->object + bindings->team );
			const auto scene = memory::safe_read<std::uintptr_t>( pawn->object + bindings->scene ).value_or( 0 );
			if ( !health || *health <= 0 || *health > 10000 || !life || *life != 0 || !team || *team < 2 || *team > 3 ||
				 !scene || memory::safe_read<std::uint8_t>( scene + combat_offset( { "CGameSceneNode", "m_bDormant" } ) ) != 0 ||
				 ( !local->other_team( *team ) && !features::esp::player::backtrack_skeleton_enabled( 1 ) ) ||
				 memory::safe_read<std::uint32_t>( r.object + bindings->pawn_handle ) != pawn_handle ) continue;
			active.push_back( *pawn );
			
		}

		std::unordered_set<std::uintptr_t> active_pawns;
		for ( const auto& pawn : active )
		{
			const auto current = entities->by_handle( pawn.handle );
			if ( !current || current->object != pawn.object || current->identity != pawn.identity ) continue;
			active_pawns.insert( pawn.object );
			auto& records = m_records[ pawn.object ];
			if ( !records.empty( ) && records.front( ).pawn_handle != pawn.handle ) records.clear( );
			// Keep a live pose even when the latest network simulation timestamp is
			// older than the backtrack window. Do not turn it into a rewind record.
			record rec{ };
			if ( !rec.setup( pawn.object ) )
			{
				records.clear( );
				continue;
			}
			if ( !records.empty( ) && history_discontinuity( records.front( ).game_scene_node, rec.game_scene_node,
				records.front( ).origin, rec.origin, records.front( ).simulation_time, rec.simulation_time ) ) records.clear( );
			rec.pawn_handle = pawn.handle;
			rec.current_pose = true;
			if ( !records.empty( ) && rec.simulation_time == records.front( ).simulation_time )
			{
				records.front( ) = std::move( rec );
			}
			else
			{
				if ( !records.empty( ) ) records.front( ).current_pose = false;
				records.emplace_front( std::move( rec ) );
			}

			while ( records.size( ) > 48 )
			{
				records.pop_back( );
			}
		}

		std::erase_if( m_records, [ & ]( const auto& entry ) { return !active_pawns.contains( entry.first ); } );
		const auto history_limit_ms = features::combat::automatic_history_ms( );
		const float limit_sec = float( history_limit_ms ) / 1000.f;
		for ( auto& [pawn_id, records] : m_records )
		{
			for ( auto& rec : records )
			{
				const auto delta = local->current_time ? *local->current_time - rec.simulation_time : NAN;
				rec.was_valid = rec.valid && std::isfinite( rec.simulation_time ) && rec.simulation_time > 0.f &&
					std::isfinite( delta ) && delta >= -0.015625f && delta <= limit_sec;
			}
		}
		if ( features::esp::player::wants_backtrack_history( ) )
		{
			std::vector<features::esp::player::backtrack_pose> poses;
			poses.reserve( m_records.size( ) );
			for ( const auto& [pawn_id, records] : m_records )
			{
				for ( auto it = records.rbegin( ); it != records.rend( ); ++it )
				{
					if ( !it->valid || !local->current_time || !features::esp::player::visual_history_time_valid( it->simulation_time,
						*local->current_time, history_limit_ms ) ) continue;
					if ( auto matrices = features::esp::player::make_history_pose( std::span( it->bones ), it->bone_count ); matrices && features::esp::player::visual_pose_bounded( *matrices, it->bone_count, it->origin ) ) {
						poses.push_back( { pawn_id, it->pawn_handle, it->simulation_time, it->bone_count, std::move( *matrices ), it->origin } );
						
					}
					break;
				}
			}
			features::esp::player::pending_backtrack_poses.publish( std::move( poses ) );
		}
	}

	shared::lagcomp::record* shared::lagcomp::get_oldest_valid( std::uintptr_t pawn_id )
	{
		auto it = m_records.find( pawn_id );
		if ( it == m_records.end( ) || it->second.empty( ) )
		{
			return nullptr;
		}

		for ( auto rit = it->second.rbegin( ); rit != it->second.rend( ); ++rit )
		{
			if ( rit->is_valid( ) )
			{
				return &( *rit );
			}
		}

		return nullptr;
	}

	shared::lagcomp::record* shared::lagcomp::get_oldest_was_valid( std::uintptr_t pawn_id )
	{
		auto it = m_records.find( pawn_id );
		if ( it == m_records.end( ) || it->second.empty( ) )
		{
			return nullptr;
		}

		for ( auto rit = it->second.rbegin( ); rit != it->second.rend( ); ++rit )
		{
			if ( rit->was_valid )
			{
				return &( *rit );
			}
		}

		return nullptr;
	}

	std::optional<shared::lagcomp::visual_record> shared::lagcomp::get_oldest_was_valid_visual( std::uintptr_t pawn_id ) const
	{
		const auto it = m_records.find( pawn_id );
		if ( it == m_records.end( ) || it->second.empty( ) )
		{
			return std::nullopt;
		}

		for ( auto rit = it->second.rbegin( ); rit != it->second.rend( ); ++rit )
		{
			if ( !rit->valid || !is_time_valid( rit->simulation_time ) )
			{
				continue;
			}
			visual_record out{ };
			out.simulation_time = rit->simulation_time;
			out.tick = rit->tick;
			out.origin = rit->origin;
			out.bone_count = std::clamp( rit->bone_count, 0, 128 );
			std::copy_n( rit->bones, std::min( out.bone_count, 128 ), out.bones.begin( ) );
			return out;
		}

		return std::nullopt;
	}

	std::vector<shared::lagcomp::record*> shared::lagcomp::get_valid_records( std::uintptr_t pawn_id )
	{
		std::vector<record*> result;

		auto it = m_records.find( pawn_id );
		if ( it == m_records.end( ) )
		{
			return result;
		}

		result.reserve( it->second.size( ) );
		for ( auto& rec : it->second )
		{
			if ( rec.is_valid( ) )
			{
				result.push_back( &rec );
			}
		}

		return result;
	}

	std::array<velocity::game::bone_data, 128> shared::lagcomp::get_skeleton( const record& rec ) const
	{
		std::array<velocity::game::bone_data, 128> skeleton{};
		if ( rec.valid )
		{
			std::copy_n( rec.bones, std::clamp( rec.bone_count, 0, 128 ), skeleton.begin( ) );
		}
		return skeleton;
	}

	void shared::shoot_history::snapshot( std::uintptr_t local_pawn, std::uintptr_t weapon_services, velocity::game::native_command* command )
	{
		m_count = 0; m_client_tick = 0; m_server_tick = 0; m_client_tick_frac = 0; m_lerp_ticks_int = 0; m_lerp_ticks_frac = 0;
		if ( !local_pawn || !weapon_services || !command ) return;
		const auto live_eye = g_shared.get_eye_position( local_pawn );
		if ( !std::isfinite( live_eye.x ) || !std::isfinite( live_eye.y ) || !std::isfinite( live_eye.z ) ) return;
		const auto local = velocity::game::latest_local_player( );
		m_server_tick = local && local->current_time ? int( std::round( *local->current_time * 64.f ) ) : 0;
		const auto* base = proto::impl_ptr<proto::base_usercmd_pb>( command->message.m_base );
		m_client_tick = base ? base->client_tick( ) : m_server_tick;
		const auto count = command->message.input_history_size( );
		if ( count < 0 || count > 4096 ) return;
		// The attack is attached to the final sample. If that sample has no
		// shoot position, let the caller fall back to the live eye instead of
		// borrowing a position from an older sample.
		for ( int i = std::max( 0, count - 1 ); i < count; ++i )
		{
			const auto* entry = command->message.mutable_input_history( i );
			const auto* position = entry && entry->has_shoot_position( ) ? entry->shoot_position( ) : nullptr;
			if ( !position || !entry->has_player_tick_count( ) ) continue;
			const math::vector3 eye{ position->x( ), position->y( ), position->z( ) };
			// A present protobuf submessage may still contain default zeroes.
			// Never scan from a position unrelated to the live local pawn.
			if ( eye.length_sqr( ) < .01f || ( eye - live_eye ).length_sqr( ) > 128.f * 128.f ) continue;
			const auto fraction = entry->player_tick_fraction( );
			if ( !std::isfinite( eye.x ) || !std::isfinite( eye.y ) || !std::isfinite( eye.z ) || eye.length_sqr( ) > 1e12f || !std::isfinite( fraction ) || fraction < 0 || fraction >= 1 || entry->player_tick_count( ) <= 0 ) continue;
			m_entries[ m_count++ ] = { entry->player_tick_count( ), fraction, eye };
			m_client_tick_frac = fraction;
			if ( entry->has_render_tick_count( ) ) m_lerp_ticks_int = std::clamp( entry->player_tick_count( ) - entry->render_tick_count( ), 0, 64 );
		}

	}

	shared::shoot_history::eye_candidates shared::shoot_history::get_candidates( ) const
	{
		eye_candidates out{};
		if ( !m_count ) return out;
		const auto add = [ & ]( const ring_entry& entry ) {
			out.entries[ out.count++ ] = { entry.position, entry.tick, entry.fraction, m_lerp_ticks_int, m_lerp_ticks_frac, false };
		};
		add( m_entries[ m_count - 1 ] );
		// fire_gun writes the attack to the final input-history sample. Scanning
		// from an earlier sample can see around a wall from a position the actual
		// shot will not use, particularly while peeking.
		return out;
	}

	void shared::update( )
	{
		m_ctx = { };
		if ( !velocity::game::combat_bindings_ready( ) ) return;
		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->alive( ) || !local->pawn_handle )
		{
			m_last_shoot_tick = 0; m_last_fire_time = -1.f; m_cooldown_owner = 0; m_cooldown_weapon = 0;
			return;
		}
		if ( m_cooldown_owner != local->identity( ) )
		{
			m_last_shoot_tick = 0; m_last_fire_time = -1.f; m_cooldown_weapon = 0;
			m_cooldown_owner = local->identity( );
		}

		const auto entities = velocity::game::runtime_entities( );
		if ( !entities )
		{
			return;
		}

		const auto pawn_rec = entities->by_handle( local->pawn_handle );
		if ( !pawn_rec || !pawn_rec->object )
		{
			return;
		}

		m_ctx.current_time = local->current_time.value_or( 0.0f );
		if ( local->current_time && m_last_fire_time >= 0.f && *local->current_time < m_last_fire_time )
		{
			m_last_fire_time = -1.f; m_last_shoot_tick = 0;
		}
		m_ctx.current_tick = static_cast<int>( std::round( m_ctx.current_time * 64.0f ) );
		m_ctx.is_scoped = local->scoped;

		m_ctx.weapon_services = memory::safe_read<std::uintptr_t>(
			pawn_rec->object + combat_offset( { "C_BasePlayerPawn", "m_pWeaponServices" } ) ).value_or( 0 );
		if ( !m_ctx.weapon_services )
		{
			return;
		}

		const auto weapon_handle = memory::safe_read<std::uint32_t>(
			m_ctx.weapon_services + combat_offset( { "CPlayer_WeaponServices", "m_hActiveWeapon" } ) ).value_or( 0 );
		if ( !weapon_handle )
		{
			return;
		}
		if ( m_cooldown_weapon != weapon_handle )
		{
			m_last_fire_time = -1.f;
			m_cooldown_weapon = weapon_handle;
		}

		const auto weapon_rec = entities->by_handle( weapon_handle );
		if ( !weapon_rec || !weapon_rec->object )
		{
			return;
		}

		m_ctx.weapon = weapon_rec->object;
		const auto item = m_ctx.weapon + combat_offset( { "C_EconEntity", "m_AttributeManager" } ) + combat_offset( { "C_AttributeContainer", "m_Item" } );
		m_ctx.item_def_idx = memory::safe_read<std::uint16_t>( item + combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } ) ).value_or( 0 );
		const auto bindings = velocity::game::current_player_bindings( );
		if ( !bindings ) return;
		m_ctx.weapon_vdata = memory::safe_read<std::uintptr_t>( m_ctx.weapon + bindings->vdata ).value_or( 0 );
		if ( !m_ctx.weapon_vdata )
		{
			return;
		}

		m_ctx.range = memory::safe_read<float>(
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flRange" } ) ).value_or( 8192.0f );
		m_ctx.weapon_type = memory::safe_read<std::uint32_t>(
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_WeaponType" } ) ).value_or( 0 );
		m_ctx.num_bullets = memory::safe_read<int>(
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_nNumBullets" } ) ).value_or( 1 );
		m_ctx.recoil_index = memory::safe_read<float>(
			m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_flRecoilIndex" } ) ).value_or( 0.0f );
		m_ctx.weapon_max_speed = memory::safe_read<float>(
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flMaxSpeed" } ) ).value_or( 250.0f );
		m_ctx.valid = true;

		m_pen.prepare( m_ctx.weapon_vdata, m_ctx.weapon );
	}

	void shared::invalidate_if_needed( )
	{
		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->alive( ) )
		{
			m_ctx = { };
			m_last_shoot_tick = 0;
			m_last_fire_time = -1.f;
			m_cooldown_owner = 0; m_cooldown_weapon = 0;
		}
	}


	math::vector2 shared::calculate_spread( int seed, float accuracy, float spread, float recoil_index, int item_def_idx, int num_bullets ) const
	{
		const auto mode = item_def_idx == 64 ? memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } ) ).value_or( 0 ) : 0;
		return cached_spread( seed, accuracy, spread, recoil_index, item_def_idx, num_bullets, mode );
	}

	math::vector3 shared::get_aim_punch( std::uintptr_t local_pawn ) const
	{
		return velocity::game::native_aim_punch( local_pawn ).value_or( math::vector3{ INFINITY, INFINITY, INFINITY } );
	}

	std::optional<float> shared::calculate_hitchance( const math::vector3& shoot_position, const math::vector3& aim_angle, const velocity::game::hitbox_entry& hitbox, const velocity::game::bone_data& pose, float inaccuracy, float spread, int samples ) const
	{
		const bool is_capsule = hitbox.radius > 0.001f;
		if ( !std::isfinite( inaccuracy ) || !std::isfinite( spread ) || inaccuracy < 0.f || spread < 0.f ||
			 !finite_vector( shoot_position ) || !finite_vector( aim_angle ) || !finite_vector( pose.position ) ||
				 !finite_vector( hitbox.mins ) || !finite_vector( hitbox.maxs ) || !std::isfinite( hitbox.radius ) || hitbox.radius < 0.f ||
			 ( !is_capsule && ( hitbox.mins.x > hitbox.maxs.x || hitbox.mins.y > hitbox.maxs.y || hitbox.mins.z > hitbox.maxs.z ) ) ||
			 ( !hitbox.translation_only && ( !std::isfinite( pose.rotation.x ) || !std::isfinite( pose.rotation.y ) ||
			 !std::isfinite( pose.rotation.z ) || !std::isfinite( pose.rotation.w ) ) ) ) return {};
		if ( samples <= 0 ) return {};
		auto bone = pose;
		if ( hitbox.translation_only ) bone.rotation = {};
		const float total = spread + inaccuracy;
		if ( total < 0.0001f )
		{
			return 1.0f;
		}
		const auto capsule_start = bone.rotation.rotate_vector( hitbox.mins ) + bone.position;
		const auto capsule_end = bone.rotation.rotate_vector( hitbox.maxs ) + bone.position;

		math::vector3 forward{ }, left{ }, up{ };
		math::helpers::angle_vectors_left( aim_angle, &forward, &left, &up );
		const auto mode = m_ctx.item_def_idx == 64 ? memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } ) ).value_or( 0 ) : 0;

		int hits = 0;
		for ( int i = 0; i < samples; ++i )
		{
			const auto calc_spread = cached_spread( i, inaccuracy, spread, m_ctx.recoil_index, m_ctx.item_def_idx, m_ctx.num_bullets, mode );
			if ( !std::isfinite( calc_spread.x ) || !std::isfinite( calc_spread.y ) ) return {};
			const auto direction = ( forward + ( left * calc_spread.x ) + ( up * calc_spread.y ) ).normalized( );
			if ( !finite_vector( direction ) ) return {};
			const auto ray_end = direction * 8192.0f;

			bool hit = false;
			if ( is_capsule )
			{
				float fraction = 1.0f;
				// Evaluate hitchance against a slightly inset capsule so grazing rim rays don't inflate HC
				const float eval_radius = std::max( hitbox.radius * 0.70f, hitbox.radius * 0.90f - 0.25f );
				hit = ray_vs_capsule( shoot_position, ray_end, capsule_start, capsule_end, eval_radius, fraction );
			}
			else
			{
				auto inverse = bone.rotation; inverse.x = -inverse.x; inverse.y = -inverse.y; inverse.z = -inverse.z;
				const auto origin = inverse.rotate_vector( shoot_position - bone.position ), ray = inverse.rotate_vector( ray_end );
				float enter = 0, leave = 1;
				const auto axis = [ & ]( float position, float delta, float minimum, float maximum ) {
					if ( std::abs( delta ) < 1e-8f ) return position >= minimum && position <= maximum;
					auto first = ( minimum - position ) / delta, second = ( maximum - position ) / delta;
					if ( first > second ) std::swap( first, second );
					enter = std::max( enter, first ); leave = std::min( leave, second ); return enter <= leave;
				};
				hit = axis( origin.x, ray.x, hitbox.mins.x, hitbox.maxs.x ) && axis( origin.y, ray.y, hitbox.mins.y, hitbox.maxs.y ) && axis( origin.z, ray.z, hitbox.mins.z, hitbox.maxs.z );
			}

			if ( hit )
			{
				++hits;
			}
		}

		return static_cast<float>( hits ) / static_cast<float>( samples );
	}

	std::optional<math::vector3> shared::find_spread_correction( const math::vector3& aim_angle, int tick ) const
	{
		return find_spread_correction( aim_angle, tick, m_ctx.inaccuracy, m_ctx.spread, m_ctx.recoil_index );
	}

	std::optional<math::vector3> shared::find_spread_correction( const math::vector3& aim_angle, int tick, float inaccuracy, float spread, float recoil ) const
	{
		if ( !m_ctx.valid || !m_ctx.weapon || tick <= 0 ) return {};
		// When the server disables weapon spread, applying an inverse spread
		// would itself move an otherwise accurate shot away from the target.
		if ( velocity::game::latest_convars( ).weapon_accuracy_nospread.value_or( false ) )
			return math::vector3{ aim_angle.x, aim_angle.y, 0.f };
		if ( !std::isfinite( inaccuracy ) || !std::isfinite( spread ) || !std::isfinite( recoil ) || inaccuracy < 0.f || spread < 0.f ) return {};
		const auto mode = m_ctx.item_def_idx == 64 ? memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } ) ) : std::optional<int>{ 0 };
		if ( !mode ) return {};
		return invert_spread( aim_angle, tick,
			[]( const math::vector3& angles, int shot_tick ) { return velocity::game::native_spread_seed( angles, shot_tick ); },
			[&]( std::uint32_t seed ) { return velocity::game::native_calculate_spread( static_cast<int>( seed ), inaccuracy,
				spread, recoil, m_ctx.item_def_idx, m_ctx.num_bullets, *mode ); } );
	}

	math::vector3 shared::get_eye_position( std::uintptr_t local_pawn ) const
	{
		if ( !local_pawn || !velocity::game::combat_bindings_ready( ) ) return { INFINITY, INFINITY, INFINITY };
		const auto scene = memory::safe_read<std::uintptr_t>( local_pawn + combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) ).value_or( 0 );
		const auto origin = memory::safe_read<math::vector3>( scene + combat_offset( { "CGameSceneNode", "m_vecAbsOrigin" } ) );
		const auto view = local_pawn + combat_offset( { "C_BaseModelEntity", "m_vecViewOffset" } );
		const auto x = memory::safe_read<float>( view + combat_offset( { "CNetworkViewOffsetVector", "m_vecX" } ) ), y = memory::safe_read<float>( view + combat_offset( { "CNetworkViewOffsetVector", "m_vecY" } ) ), z = memory::safe_read<float>( view + combat_offset( { "CNetworkViewOffsetVector", "m_vecZ" } ) );
		if ( !origin || !x || !y || !z || !std::isfinite( origin->x ) || !std::isfinite( origin->y ) || !std::isfinite( origin->z ) || !std::isfinite( *x ) || !std::isfinite( *y ) || !std::isfinite( *z ) || std::abs( *x ) > 64 || std::abs( *y ) > 64 || *z < 0 || *z > 128 ) return { INFINITY, INFINITY, INFINITY };
		return *origin + math::vector3{ *x, *y, *z };
	}

	math::vector3 shared::get_shoot_position( ) const
	{
		const auto local = velocity::game::latest_local_player( );
		if ( !local ) return { };
		const auto entities = velocity::game::runtime_entities( );
		if ( !entities ) return { };
		const auto pawn = entities->by_handle( local->pawn_handle );
		if ( !pawn ) return { };
		return get_eye_position( pawn->object );
	}

	math::vector3 shared::get_interpolated_shoot_position( std::uintptr_t local_pawn, bool newest ) const
	{
		const auto candidates = m_sh.get_candidates( );
		if ( candidates.count ) return candidates.entries[ newest ? 0 : candidates.count - 1 ].position;
		return get_eye_position( local_pawn );
	}

	int shared::calculate_stop_ticks( const math::vector3& velocity, float max_speed, std::uintptr_t local_pawn ) const
	{
		const auto& cv = velocity::game::latest_convars( );
		const auto movement = local_pawn ? memory::safe_read<std::uintptr_t>( local_pawn + combat_offset( { "C_BasePlayerPawn", "m_pMovementServices" } ) ).value_or( 0 ) : 0;
		const auto pre = systems::prediction::capture_prestate( local_pawn, movement );
		const auto max_move_speed = movement ? memory::safe_read<float>( movement + combat_offset( { "CPlayer_MovementServices", "m_flMaxspeed" } ) ).value_or( 250.f ) : 250.f;
		return stop_ticks( velocity.length_2d( ), max_speed, pre ? pre->surface_friction : 1.f,
			cv.friction.value_or( 5.2f ), cv.stop_speed.value_or( 80.f ), cv.acceleration.value_or( 5.5f ), m_ctx.is_scoped, max_move_speed );
	}

	float shared::get_spread( ) const
	{
		return velocity::game::native_weapon_spread( m_ctx.weapon ).value_or( INFINITY );
	}

	float shared::get_inaccuracy( bool update_accuracy_penalty ) const
	{
		return velocity::game::native_weapon_inaccuracy( m_ctx.weapon, update_accuracy_penalty ).value_or( INFINITY );
	}

	float shared::get_inaccuracy_at_velocity( std::uintptr_t local_pawn, const math::vector3& velocity ) const
	{
		if ( !local_pawn || !m_ctx.valid || !std::isfinite( velocity.x ) || !std::isfinite( velocity.y ) || !std::isfinite( velocity.z ) ) return INFINITY;
		const auto velocity_at = local_pawn + combat_offset( { "C_BaseEntity", "m_vecAbsVelocity" } );
		const auto flags_at = local_pawn + combat_offset( { "C_BaseEntity", "m_iEFlags" } );
		const auto saved_velocity = memory::safe_read<math::vector3>( velocity_at );
		const auto saved_flags = memory::safe_read<std::uint32_t>( flags_at );
		if ( !saved_velocity || !saved_flags ) return INFINITY;
		if ( !memory::safe_write( velocity_at, velocity ) ) return INFINITY;
		if ( !memory::safe_write( flags_at, *saved_flags & ~0x1000u ) ) { ( void )memory::safe_write( velocity_at, *saved_velocity ); return INFINITY; }
		const auto value = velocity::game::native_weapon_inaccuracy( m_ctx.weapon, true );
		const auto restored_velocity = memory::safe_write( velocity_at, *saved_velocity ), restored_flags = memory::safe_write( flags_at, *saved_flags );
		return restored_velocity && restored_flags ? value.value_or( INFINITY ) : INFINITY;
	}

	float shared::get_air_inaccuracy( float vertical_speed, float jump_initial, float jump_apex ) const
	{
		constexpr float sqrt_threshold = 17.37795666f;
		const float val = ( ( std::sqrt( std::fabs( vertical_speed ) ) - sqrt_threshold * 0.25f ) * ( jump_initial - jump_apex ) ) / ( sqrt_threshold * 0.75f ) + jump_apex;
		return std::clamp( val, 0.0f, jump_initial * 2.0f );
	}

	bool shared::can_shoot( velocity::game::native_command* cmd, std::uintptr_t local_controller, bool check_next_attack ) const
	{
		if ( !m_ctx.valid || !m_ctx.weapon || !cmd || !local_controller || !velocity::game::combat_bindings_ready( ) ) return false;
		const auto local = velocity::game::latest_local_player( );
		if ( !local || !local->alive( ) || local->in_freezetime || local->in_cinematic ) return false;
		if ( m_ctx.weapon_type != cstypes::weapon_type::knife )
		{
			const auto reload = memory::safe_read<std::uint8_t>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_bInReload" } ) );
			const auto clip = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_iClip1" } ) );
			if ( !reload || *reload || !clip || *clip <= 0 ) return false;
		}
		if ( !check_next_attack ) return true;
		const auto tick = memory::safe_read<int>( local_controller + combat_offset( { "CBasePlayerController", "m_nTickBase" } ) );
		if ( !tick || *tick < m_last_shoot_tick + 2 ) return false;
		const auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
		const auto client_tick = base ? base->m_client_tick : *tick;
		if ( m_ctx.weapon_type == cstypes::weapon_type::knife )
		{
			const auto next = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick" } ) );
			if ( !next ) return false;
			const auto secondary = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextSecondaryAttackTick" } ) );
			return secondary && ( client_tick >= *next || client_tick >= *secondary );
		}
		// On weapon change the local cycle timer has no history yet. Respect the
		// weapon's initial ready tick before accepting the first shot. Once we
		// have fired, prediction can leave that networked tick stale, so the
		// per-weapon local cycle below remains authoritative for later shots.
		if ( m_last_fire_time < 0.f )
		{
			const auto next = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick" } ) );
			if ( next && *next > 0 && client_tick < *next ) return false;
		}
		if ( m_ctx.weapon_vdata && m_last_fire_time >= 0.0f )
		{
			const auto cycle = memory::safe_read<float>( m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flCycleTime" } ) );
			// current_time can lag tick_base by a tick; a boundary-equal command
			// was sometimes sent before the weapon actually finished its cycle.
			// Give the server one tick of margin instead of generating a dry shot.
			if ( cycle && std::isfinite( *cycle ) && *cycle > 0.0f && m_ctx.current_time < m_last_fire_time + *cycle + cstypes::tick_interval ) return false;
		}
		// Linux prediction leaves this networked tick stale after a local shot.
		// The local cycle gate above is the usable firearm cooldown; applying the
		// stale tick as a second gate makes every later shot intermittent.
		return true;
	}

	bool shared::is_max_accuracy( float inaccuracy ) const
	{
		if ( !m_ctx.valid || !std::isfinite( inaccuracy ) || inaccuracy < 0 ) return false;
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		const auto pawn = local && entities ? entities->by_handle( local->pawn_handle ) : std::nullopt;
		if ( !pawn || !local ) return false;
		const auto flags = memory::safe_read<std::uint32_t>( pawn->object + combat_offset( { "C_BaseEntity", "m_fFlags" } ) );
		if ( !flags ) return false;
		float apex = 0.f, penalty = 0.f;
		if ( !( *flags & 1 ) )
		{
			const auto air = memory::safe_read<float>( m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyJumpApex" } ) );
			const auto current = memory::safe_read<float>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_fAccuracyPenalty" } ) );
			if ( !air || !current ) return false;
			apex = *air; penalty = *current;
		}
		return maximum_accuracy( ( *flags & 1 ) != 0, ( *flags & 4 ) != 0,
			m_ctx.weapon_type == cstypes::weapon_type::sniper, m_ctx.is_scoped,
			local->velocity.length_2d( ), m_ctx.weapon_max_speed, inaccuracy, apex, penalty );
	}

	bool shared::ray_vs_capsule( const math::vector3& ray_origin, const math::vector3& ray_dir,
								 const math::vector3& capsule_a, const math::vector3& capsule_b,
								 float radius, float& out_fraction ) const
	{
		if ( !valid_capsule_ray( ray_origin, ray_dir, capsule_a, capsule_b, radius ) ) return false;
		const auto ab = capsule_b - capsule_a;
		const auto ab_sq = ab.dot( ab );
		const auto oc = ray_origin - capsule_a;
		const auto dir_sq = ray_dir.dot( ray_dir );

		if ( dir_sq < 1e-8f )
		{
			return false;
		}

		float best_t = 1.0f;
		bool hit = false;

		if ( ab_sq > 1e-8f )
		{
			const float m = ab.dot( ray_dir ) / ab_sq;
			const float n = ab.dot( oc ) / ab_sq;

			const auto d_perp = ray_dir - ab * m;
			const auto oc_perp = oc - ab * n;

			const auto a = d_perp.dot( d_perp );
			const auto half_b = d_perp.dot( oc_perp );
			const auto c = oc_perp.dot( oc_perp ) - radius * radius;

			if ( a > 1e-8f )
			{
				const auto disc = half_b * half_b - a * c;
				if ( disc >= 0.0f )
				{
					const auto sqrt_disc = std::sqrt( disc );
					for ( int r = 0; r < 2; ++r )
					{
						const auto t = ( -half_b + ( r == 0 ? -sqrt_disc : sqrt_disc ) ) / a;
						if ( t < 0.0f || t >= best_t ) continue;

						const auto s = m * t + n;
						if ( s >= 0.0f && s <= 1.0f )
						{
							best_t = t;
							hit = true;
							break;
						}
					}
				}
			}
		}

		const math::vector3 caps[]{ capsule_a, capsule_b };
		for ( int i = 0; i < 2; ++i )
		{
			const auto co = ray_origin - caps[ i ];
			const auto half_b = co.dot( ray_dir );
			const auto c = co.dot( co ) - radius * radius;
			const auto disc = half_b * half_b - dir_sq * c;

			if ( disc < 0.0f ) continue;
			const auto sqrt_disc = std::sqrt( disc );

			for ( int r = 0; r < 2; ++r )
			{
				const auto t = ( -half_b + ( r == 0 ? -sqrt_disc : sqrt_disc ) ) / dir_sq;
				if ( t < 0.0f || t >= best_t ) continue;

				if ( ab_sq > 1e-8f )
				{
					const auto hit_point = ray_origin + ray_dir * t - caps[ i ];
					const auto sign = i == 0 ? -1.0f : 1.0f;
					if ( sign * ab.dot( hit_point ) < 0.0f ) continue;
				}

				best_t = t;
				hit = true;
				break;
			}
		}

		if ( hit )
		{
			out_fraction = best_t;
		}

		return hit;
	}

	void shared::apply_backtrack( proto::csgo_usercmd_pb& user_cmd, const lagcomp::record& rec, int target_ent_index )
	{
		if ( rec.current_pose || rec.extrapolated ) return;
		constexpr float tick_interval = 0.015625f;
		const float exact_ticks = rec.simulation_time / tick_interval;
		const int target_tick = static_cast<int>( std::floor( exact_ticks ) );
		const float target_frac = exact_ticks - static_cast<float>( target_tick );

		const int history_size = user_cmd.input_history_size( );
		// Only the firing sample rewinds the target; the shooter keeps its own clock.
		if ( history_size <= 0 ) return;
		auto* entry = user_cmd.mutable_input_history( history_size - 1 );
		if ( !entry ) return;

		entry->set_render_tick_count( target_tick + 1 );
		entry->set_render_tick_fraction( target_frac );

		if ( target_ent_index > 0 ) entry->set_target_ent_index( target_ent_index );

		const int dst_tick = target_tick + ( target_frac > 0.0f ? 1 : 0 );
		if ( auto* interp0 = entry->mutable_sv_interp0( ) )
		{
			interp0->set_src_tick( target_tick );
			interp0->set_dst_tick( dst_tick );
			interp0->set_frac( target_frac );
		}
		if ( auto* interp1 = entry->mutable_sv_interp1( ) )
		{
			interp1->set_src_tick( target_tick );
			interp1->set_dst_tick( dst_tick );
			interp1->set_frac( target_frac );
		}
		if ( auto* cl_interp = entry->mutable_cl_interp( ) )
		{
			cl_interp->set_frac( 0.0f );
		}

		if ( auto* abs_pos = entry->mutable_target_abs_pos_check( ) )
		{
			abs_pos->set_x( rec.origin.x );
			abs_pos->set_y( rec.origin.y );
			abs_pos->set_z( rec.origin.z );
		}

		if ( auto* abs_ang = entry->mutable_target_abs_ang_check( ) )
		{
			abs_ang->set_x( rec.rotation.x );
			abs_ang->set_y( rec.rotation.y );
			abs_ang->set_z( rec.rotation.z );
		}

		const auto hitboxes = velocity::game::query_hitboxes( rec.game_scene_node );
		const auto head = std::find_if( hitboxes.begin( ), hitboxes.end( ), []( const auto& box ) { return box.index == 0; } );
		if ( head != hitboxes.end( ) && head->bone >= 0 && head->bone < rec.bone_count )
		{
			if ( auto* position = entry->mutable_target_head_pos_check( ) )
			{
				const auto& bone = rec.bones[ head->bone ];
				position->set_x( bone.position.x ); position->set_y( bone.position.y ); position->set_z( bone.position.z );
			}
		}
	}

} // namespace features::combat
