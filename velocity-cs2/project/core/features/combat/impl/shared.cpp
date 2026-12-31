#include <core/features/combat/movement_prediction.hpp>
#include <core/features/combat/aim_refinement.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/accuracy.hpp>
#include <core/features/combat/shot_geometry.hpp>
#include <core/features/combat/nospread.hpp>
#include <core/features/combat/shot_history.hpp>
#include <core/features/esp/player/history_pose.hpp>
#include <core/features/combat/history_timing.hpp>
#include <core/features/esp/player/history_settings.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/prediction.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <core/systems/native_bullet_segments.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/math/math.hpp>
#include <utilities/cstypes.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace features::combat {
	using velocity::game::combat_offset;

	namespace {
		std::optional<velocity::game::spread_pattern> cached_pattern( std::uintptr_t weapon, int seed, float accuracy, float spread, float recoil, int item, int bullets, int mode )
		{
			struct sample_cache {
				std::uintptr_t weapon{};
				float accuracy{}, spread{}, recoil{};
				int item{}, bullets{}, mode{};
				std::array<velocity::game::spread_pattern, 256> samples{};
				std::array<bool, 256> valid{};
			};
			static thread_local std::unique_ptr<sample_cache> cache_storage;
			if ( !cache_storage ) cache_storage = std::make_unique<sample_cache>();
			auto& cache = *cache_storage;
			if ( cache.weapon != weapon || cache.accuracy != accuracy || cache.spread != spread || cache.recoil != recoil ||
				cache.item != item || cache.bullets != bullets || cache.mode != mode ) {
				cache.weapon = weapon; cache.accuracy = accuracy; cache.spread = spread; cache.recoil = recoil;
				cache.item = item; cache.bullets = bullets; cache.mode = mode; cache.valid.fill(false);
			}
			if ( seed >= 0 && seed < 256 && cache.valid[seed] ) return cache.samples[seed];
			const auto value = velocity::game::native_spread_pattern(seed, accuracy, spread, recoil, item, bullets, mode);
			if ( value && seed >= 0 && seed < 256 ) { cache.samples[seed] = *value; cache.valid[seed] = true; }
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
	std::optional<float> shared::penetration::trace_damage( const math::vector3& start, const math::vector3& end, std::uintptr_t skip, std::uintptr_t target, bool& penetrated, std::uint64_t mask, std::uint8_t layer, const run_context* context, int hitgroup, float minimum_damage, int local_team, const math::vector3* target_point, velocity::game::trace_line_batch* line_batch, int* actual_hitgroup ) const
	{
		penetrated = false;
		const auto delta = end - start;
		const auto distance = delta.length( );
		if ( !std::isfinite( distance ) || distance <= .001f || distance > m_weapon_data.range || m_weapon_data.damage <= 0 || m_weapon_data.range_modifier <= 0 || m_weapon_data.range_modifier > 1 ) return {};
		const auto backend = line_batch ? std::optional{line_batch->backend} :
			context && context->native_trace ? std::optional{context->native_trace->backend} : velocity::game::acquire_trace_backend();
		if ( !backend ) return {};
		const bool use_minimum = context && std::isfinite(minimum_damage) && minimum_damage > 0.f &&
			std::isfinite(context->armor_ratio) && context->armor_ratio >= 0.f && context->armor_ratio <= 2.f &&
			std::isfinite(context->headshot_multiplier) && context->headshot_multiplier >= 0.f &&
			std::isfinite(context->scales.ct_head) && context->scales.ct_head >= 0.f && std::isfinite(context->scales.t_head) && context->scales.t_head >= 0.f &&
			std::isfinite(context->scales.ct_body) && context->scales.ct_body >= 0.f && std::isfinite(context->scales.t_body) && context->scales.t_body >= 0.f;
		const auto meets_minimum = [&](float raw) {
			if (!use_minimum) return true;
			scale_damage(hitgroup, context->target_armor, context->has_helmet, context->target_team, context->armor_ratio, context->headshot_multiplier, context->scales, raw);
			return std::isfinite(raw) && raw >= minimum_damage;
		};
		if (!meets_minimum(m_weapon_data.damage)) return 0.f;
		auto current = start;
		auto damage = m_weapon_data.damage;
		for ( int remaining = 4; remaining >= 0; --remaining )
		{
			const auto trace = line_batch
				? velocity::game::execute_trace_line_batch( *line_batch, current, end )
				: velocity::game::execute_trace( *backend, {}, current, end, skip, mask, layer );
			if ( !trace ) return {};
			const bool obstruction = trace->all_solid || ( trace->hit && ( !target || trace->hit_entity != target ) );
			// Historical penetration is disabled. A blocked ray is a failed
			// sample under that policy, while an unreadable trace is unknown.
			if ( obstruction && context && context->require_native_penetration &&
				context->record && !context->record->current_pose ) return 0.f;
			if ( obstruction && context && context->require_native_penetration &&
				( !context->record || !context->record->pawn_handle || !target || !context->native_trace ) ) return {};
			if ( obstruction && !penetrated && context && context->record && context->record->current_pose &&
				context->record->pawn_handle && target )
			{
				// Fast reject before expensive native bullet penetration: CS2 cannot
				// penetrate past 3000u, with zero penetration power, or through impenetrable materials.
				if ( m_weapon_data.penetration <= 0.f || ( trace->end - start ).length_sqr( ) > 3000.f * 3000.f )
					return 0.f;
				if ( !trace->all_solid )
				{
					if ( const auto entry = velocity::game::read_ballistic_surface( trace->surface );
						 entry && entry->penetration < .1f )
						return 0.f;
				}
				// Extend the native bullet ray to full weapon range along the aimed
				// direction instead of stopping at the approximated capsule surface,
				// which otherwise causes short-stop misses through walls.
				const auto ray_dir = ( (target_point ? *target_point : end) - start );
				const auto ray_len = ray_dir.length();
				const auto probe_end = (std::isfinite(ray_len) && ray_len > .001f)
					? (start + ray_dir * ((m_weapon_data.range - 1.f) / ray_len))
					: (target_point ? *target_point : end);
				const auto native = velocity::game::observe_native_bullet( -1, start, probe_end,
					skip, context->record->pawn_handle, local_team, m_weapon_data.damage, m_weapon_data.penetration,
					m_weapon_data.range_modifier, m_weapon_data.range, context->native_trace ? &*context->native_trace : nullptr );
				if ( native && native->status == 0 ) {
					if ( native->hitgroup <= 0 ) return 0.f;
					float check_dmg = native->damage;
					if ( use_minimum ) {
						scale_damage(native->hitgroup, context->target_armor, context->has_helmet, context->target_team,
							context->armor_ratio, context->headshot_multiplier, context->scales, check_dmg);
						if ( !std::isfinite(check_dmg) || check_dmg < minimum_damage ) return 0.f;
					}
					if ( actual_hitgroup ) *actual_hitgroup = native->hitgroup;
					penetrated = native->penetrated;
					return native->damage;
				}
				if ( native && native->status == 1 ) return 0.f;
				if ( context->require_native_penetration ) return {};
			}
			if ( obstruction && context && context->require_native_penetration ) return {};
			if ( trace->all_solid ) return 0.f;
			damage *= std::pow( m_weapon_data.range_modifier, ( trace->end - current ).length( ) / 500.f );
			if ( !meets_minimum(damage) ) return 0.f;
			if ( !obstruction ) return damage >= 1 ? damage : 0.f;
			if ( !remaining || m_weapon_data.penetration <= 0 || ( trace->end - start ).length( ) > 3000 ) return 0.f;

			const auto entry = velocity::game::read_ballistic_surface( trace->surface );
			if ( !entry ) return {};
			// This is already a hard rejection after exit discovery; reject before
			// the reverse-ray search when the entry alone is impenetrable.
			if ( entry->penetration < .1f ) return 0.f;
			const auto direction = delta / distance;
			const auto exit = surface_exit( *backend, *trace, direction, skip, mask, layer );
			const auto leaving = exit ? velocity::game::read_ballistic_surface( exit->surface ) : std::nullopt;
			if ( !exit ) return {};
			if ( !leaving ) return {};
			if ( entry->penetration < .1f || leaving->penetration < .1f ) return 0.f;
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
			if ( !std::isfinite(lost) ) return {};
			if ( lost >= damage ) return 0.f;
			damage -= lost;
			damage *= std::pow( m_weapon_data.range_modifier, std::sqrt( thickness ) / 500.f );
			if ( !meets_minimum(damage) ) return 0.f;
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

		const auto damage=memory::safe_read<int>(weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_nDamage"}));
		const auto penetration=memory::safe_read<float>(weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_flPenetration"}));
		const auto range_modifier=memory::safe_read<float>(weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_flRangeModifier"}));
		const auto range=memory::safe_read<float>(weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_flRange"}));
		const auto armor=memory::safe_read<float>(weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_flArmorRatio"}));
		const auto head=memory::safe_read<float>(weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_flHeadshotMultiplier"}));
		if (!damage || *damage<=0 || !penetration || !range_modifier || !range || !armor || !head) return;
		for (float value : {*penetration,*range_modifier,*range,*armor,*head}) if (!std::isfinite(value) || value<0.f) return;
		if (*range<=0.f || *range_modifier<=0.f || *range_modifier>1.f) return;
		m_weapon_data={true,float(*damage),*penetration,*range_modifier,*range,*armor,*head};
	}

	shared::penetration::run_context shared::penetration::prepare_target( std::uintptr_t target_pawn, lagcomp::record* record, const velocity::game::hitbox_set* hitboxes ) const
	{
		run_context ctx{ };
		ctx.target_pawn = target_pawn;
		ctx.record = record;

		if ( hitboxes ) ctx.hitboxes = *hitboxes;
		else if ( record && record->game_scene_node )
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

		if (!record || record->bone_count<=0 || record->bone_count>128 || ctx.hitboxes.count<=0 || ctx.hitboxes.count>20) return ctx;
		ctx.bounds_min = {INFINITY, INFINITY, INFINITY};
		ctx.bounds_max = {-INFINITY, -INFINITY, -INFINITY};
		bool bounded_geometry = true;
		for (const auto& box:ctx.hitboxes) {
			if (box.bone<0 || box.bone>=record->bone_count) return ctx;
			const auto& bone=record->bones[box.bone];
			if (!plausible_hitbox_bone(record->origin,bone.position) || !finite_vector(box.mins) || !finite_vector(box.maxs) ||
				!std::isfinite(box.radius) || box.radius<0.f) return ctx;
			auto rotation=box.translation_only ? math::quaternion{} : bone.rotation;
			if (!std::isfinite(rotation.x) || !std::isfinite(rotation.y) || !std::isfinite(rotation.z) || !std::isfinite(rotation.w)) return ctx;
			auto& shape=ctx.geometry[ctx.geometry_count++];
			shape.start=rotation.rotate_vector(box.mins)+bone.position;
			shape.end=rotation.rotate_vector(box.maxs)+bone.position;
			shape.position=bone.position; shape.mins=box.mins; shape.maxs=box.maxs;
			shape.radius=box.radius; shape.index=box.index;
			shape.inverse=rotation; shape.inverse.x=-rotation.x; shape.inverse.y=-rotation.y; shape.inverse.z=-rotation.z;
			shape.finalize();

			math::vector3 low{
				std::min(shape.start.x,shape.end.x)-shape.radius,
				std::min(shape.start.y,shape.end.y)-shape.radius,
				std::min(shape.start.z,shape.end.z)-shape.radius
			};
			math::vector3 high{
				std::max(shape.start.x,shape.end.x)+shape.radius,
				std::max(shape.start.y,shape.end.y)+shape.radius,
				std::max(shape.start.z,shape.end.z)+shape.radius
			};
			if ( shape.radius <= .001f )
			{
				// Bound the same inverse transform used by the box test. For
				// a non-unit quaternion its smallest scale may be below one.
				const double axis_sq = double(rotation.x)*rotation.x + double(rotation.y)*rotation.y + double(rotation.z)*rotation.z;
				const double gain_sq = std::min(1., 1. + 4.*axis_sq*(axis_sq + double(rotation.w)*rotation.w - 1.));
				if ( gain_sq < .5 )
				{
					bounded_geometry = false;
					continue;
				}
				const math::vector3 corner{
					std::max(std::abs(box.mins.x),std::abs(box.maxs.x)),
					std::max(std::abs(box.mins.y),std::abs(box.maxs.y)),
					std::max(std::abs(box.mins.z),std::abs(box.maxs.z))
				};
				const auto reach = float(corner.length() / std::sqrt(gain_sq));
				const math::vector3 extent{reach,reach,reach};
				low = bone.position - extent;
				high = bone.position + extent;
			}
			if (!shape.set_bounds(low, high)) {
				bounded_geometry = false;
				continue;
			}
			ctx.bounds_min = {std::min(ctx.bounds_min.x,shape.bounds_min.x),
				std::min(ctx.bounds_min.y,shape.bounds_min.y),std::min(ctx.bounds_min.z,shape.bounds_min.z)};
			ctx.bounds_max = {std::max(ctx.bounds_max.x,shape.bounds_max.x),
				std::max(ctx.bounds_max.y,shape.bounds_max.y),std::max(ctx.bounds_max.z,shape.bounds_max.z)};
		}
		ctx.has_bounds = bounded_geometry && ctx.geometry_count > 1 && finite_vector(ctx.bounds_min) && finite_vector(ctx.bounds_max);

		(void)refresh_target_damage(ctx);
		return ctx;
	}

	bool shared::penetration::refresh_target_damage( run_context& ctx ) const
	{
		ctx.damage_known = false;
		ctx.has_helmet = false;
		const auto target_pawn = ctx.target_pawn;
		if (!target_pawn || !ctx.record || !ctx.record->valid || !m_weapon_data.valid) return false;
		const auto armor=memory::safe_read<int>(target_pawn+combat_offset({"C_CSPlayerPawn","m_ArmorValue"}));
		const auto team=memory::safe_read<std::uint8_t>(target_pawn+combat_offset({"C_BaseEntity","m_iTeamNum"}));
		if (!armor || *armor<0 || !team || *team<2 || *team>3 || !m_weapon_data.valid) return false;
		ctx.target_armor=*armor; ctx.target_team=*team;
		if (*armor>0) {
			const auto services=memory::safe_read<std::uintptr_t>(target_pawn+combat_offset({"C_BasePlayerPawn","m_pItemServices"}));
			const auto helmet=services && *services ? memory::safe_read<bool>(*services+combat_offset({"CCSPlayer_ItemServices","m_bHasHelmet"})) : std::nullopt;
			if (!helmet) return false;
			ctx.has_helmet=*helmet;
		}
		const auto cv=velocity::game::latest_convars();
		if (!cv.damage_scale_ct_head || !cv.damage_scale_t_head || !cv.damage_scale_ct_body || !cv.damage_scale_t_body) return false;
		for (float value : {*cv.damage_scale_ct_head,*cv.damage_scale_t_head,*cv.damage_scale_ct_body,*cv.damage_scale_t_body})
			if (!std::isfinite(value) || value<0.f) return false;
		ctx.scales={*cv.damage_scale_ct_head,*cv.damage_scale_t_head,*cv.damage_scale_ct_body,*cv.damage_scale_t_body};
		ctx.armor_ratio=m_weapon_data.armor_ratio; ctx.headshot_multiplier=m_weapon_data.headshot_multiplier;
		ctx.damage_known=true;

		return true;
	}

	bool shared::penetration::run( const math::vector3& start, const math::vector3& end, const run_context& ctx, std::uintptr_t local_pawn, int local_team, result& out, std::uint64_t mask, std::uint8_t layer, float minimum_damage, int required_hitgroup, velocity::game::trace_line_batch* line_batch ) const
	{
		const auto result = evaluate(start, end, ctx, local_pawn, local_team, mask, layer, minimum_damage, required_hitgroup, line_batch);
		out = result.value_or(penetration::result{});
		return result && result->damage > 0.f;
	}

	std::optional<shared::penetration::result> shared::penetration::evaluate( const math::vector3& start, const math::vector3& end, const run_context& ctx, std::uintptr_t local_pawn, int local_team, std::uint64_t mask, std::uint8_t layer, float minimum_damage, int required_hitgroup, velocity::game::trace_line_batch* line_batch, bool trace_world, bool confirm_live_hit ) const
	{
		result out{};
		if ( !ctx.damage_known || !m_weapon_data.valid || !ctx.record || !ctx.record->valid || ctx.record->bone_count <= 0 || ctx.record->bone_count > 128 ||
			ctx.hitboxes.count <= 0 || ctx.hitboxes.count > 20 || !finite_vector(start) || !finite_vector(end) ||
			!std::isfinite(m_weapon_data.damage) || m_weapon_data.damage <= 0.f )
		{
			return {};
		}

		const auto delta = end - start;
		const auto distance = delta.length( );
		// A float endpoint formed at full weapon range can round outward when
		// adding and subtracting world coordinates.
		const auto rounding = 4.f * std::numeric_limits<float>::epsilon() *
			std::max({m_weapon_data.range, std::abs(start.x), std::abs(start.y), std::abs(start.z)});
		if ( !std::isfinite(distance) || distance <= 0.001f || distance - m_weapon_data.range > rounding )
		{
			return {};
		}


		int actual_hitbox = -1;
		float closest_hitbox_fraction = 1.0f;

		if (ctx.geometry_count<=0 || ctx.geometry_count>20) return {};
		const ray_segment ray( start, delta );
		float bounds_fraction = 1.f;
		if ( ctx.has_bounds && !segment_box_fast( ray, ctx.bounds_min, ctx.bounds_max, 1.0, bounds_fraction ) ) return out;
		for (int i=0;i<ctx.geometry_count;++i) {
			float fraction=1.f;
			if (ctx.geometry[i].intersect_fast(ray, closest_hitbox_fraction, fraction) && fraction<=closest_hitbox_fraction) {
				closest_hitbox_fraction=fraction; actual_hitbox=ctx.geometry[i].index;
			}
		}

		if ( actual_hitbox < 0 )
		{
			return out;
		}

		auto hitgroup = velocity::game::hitgroup_from_hitbox( actual_hitbox );
		const auto intercept = start + delta * std::min( 1.f, closest_hitbox_fraction + .03125f / distance );
		std::optional<float> damage;
		if ( confirm_live_hit && trace_world && ctx.record->current_pose )
		{
			using velocity::game::native_bullet_protocol::segment_status;
			if ( !ctx.native_trace || !ctx.record->pawn_handle ) return {};
			// The cached shape is only a candidate. Ask the engine to trace the
			// complete emitted ray before accepting damage on a live target.
			const auto probe = start + delta * ( (m_weapon_data.range - 1.f) / distance );
			const auto native = velocity::game::observe_native_bullet( -1, start, probe, local_pawn, ctx.record->pawn_handle,
				local_team, m_weapon_data.damage, m_weapon_data.penetration, m_weapon_data.range_modifier,
				m_weapon_data.range, &*ctx.native_trace );
			if ( !native ) return {};
			if ( native->status == int(segment_status::no_hit) ) return out;
			if ( native->status != int(segment_status::hit) ) return {};
			if ( native->hitgroup <= 0 ) return {};
			hitgroup = native->hitgroup;
			if ( native->hitbox >= 0 ) actual_hitbox = native->hitbox;
			else if ( hitgroup != velocity::game::hitgroup_from_hitbox(actual_hitbox) ) actual_hitbox = -1;
			out.penetrated = native->penetrated;
			damage = native->damage;
		}
		if ( required_hitgroup >= 0 && hitgroup != required_hitgroup ) return out;
		if ( !damage )
			damage = trace_world
				? this->trace_damage( start, intercept, local_pawn, ctx.target_pawn, out.penetrated, mask, layer, &ctx, hitgroup, minimum_damage, local_team, &intercept, line_batch, &hitgroup )
				: std::optional{m_weapon_data.damage * std::pow(m_weapon_data.range_modifier, (intercept-start).length()/500.f)};
		if ( !damage ) return {};
		if ( required_hitgroup >= 0 && hitgroup != required_hitgroup ) return out;
		const auto current_damage = *damage;

		out.hitbox = actual_hitbox;
		out.hitgroup = hitgroup;
		out.damage = current_damage;

		scale_damage( out.hitgroup, ctx.target_armor, ctx.has_helmet, ctx.target_team,
					  ctx.armor_ratio, ctx.headshot_multiplier, ctx.scales, out.damage );

		if ( !std::isfinite(out.damage) || out.damage < 0.f ) return {};
		return out;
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
			damage *= headshot_multiplier * head_scale;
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

	void shared::lagcomp::run( const velocity::game::native_command* cmd )
	{
		if ( !velocity::game::combat_bindings_ready( ) ) return;

		record::captured_render_clock frame_clock{ };
		if ( cmd )
		{
			const int hcount = cmd->message.input_history_size( );
			if ( hcount > 0 && hcount <= 4096 && velocity::game::repeated_valid( cmd->message.m_input_history ) )
			{
				const auto* entry = const_cast<velocity::game::native_command*>( cmd )->message.mutable_input_history( hcount - 1 );
				if ( entry && entry->has_render_tick_count( ) && entry->m_render_tick_count > 0 )
				{
					frame_clock.valid = true;
					frame_clock.render_tick = entry->m_render_tick_count;
					frame_clock.render_frac = entry->m_render_tick_fraction;
					frame_clock.has_render_tick = entry->has_render_tick_count( );
					frame_clock.has_render_frac = entry->has_render_tick_fraction( );
					if ( entry->has_cl_interp( ) && entry->cl_interp( ) ) frame_clock.cl_interp = *entry->cl_interp( );
					if ( entry->has_sv_interp0( ) && entry->sv_interp0( ) ) frame_clock.sv_interp0 = *entry->sv_interp0( );
					if ( entry->has_sv_interp1( ) && entry->sv_interp1( ) ) frame_clock.sv_interp1 = *entry->sv_interp1( );
				}
			}
		}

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
		active.reserve( 16 );
		const auto slots = entities->player_slots( );
		for ( const auto& r : slots )
		{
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
			auto& target = m_records[ pawn.object ];
			auto& records = target.updates;
			if ( !records.empty( ) && records.front( ).pawn_handle != pawn.handle ) records.clear( );
			// Keep a live pose even when the latest network simulation timestamp is
			// older than the backtrack window. Do not turn it into a rewind record.
			record rec{ };
			if ( !rec.setup( pawn.object ) )
			{
				target = {};
				continue;
			}
			if ( !records.empty( ) && history_discontinuity( records.front( ).game_scene_node, rec.game_scene_node,
				records.front( ).origin, rec.origin, records.front( ).simulation_time, rec.simulation_time ) )
			{
				const auto& prev = records.front( );
				if ( prev.game_scene_node == rec.game_scene_node && rec.simulation_time >= prev.simulation_time )
				{
					const float delta_sq = ( rec.origin - prev.origin ).length_sqr( );
					if ( delta_sq > 512.f * 512.f )
					{
						// True spawn/map teleport — never extrapolate across it.
						rec.teleported = true;
					}
					else if ( delta_sq > 4096.f )
					{
						rec.broke_lc = true;
						rec.has_prev_kinematics = true;
						rec.prev_velocity = prev.velocity;
						rec.prev_sim_time = prev.simulation_time;
					}
				}
				records.clear( );
			}
			rec.pawn_handle = pawn.handle;
			rec.render_clock = frame_clock;
			if ( records.empty() || rec.simulation_time != records.front().simulation_time )
			{
				rec.received_time = local->current_time;
				records.push_front(rec);
			}
			// The live bones can still move while the network simulation time
			// stays fixed. Keep the first capture for rewind and extrapolation.
			rec.current_pose = true;
			target.live = std::move(rec);

			while ( records.size( ) > 48 )
			{
				records.pop_back( );
			}
		}

		std::erase_if( m_records, [ & ]( const auto& entry ) { return !active_pawns.contains( entry.first ); } );
		const auto history_limit_ms = features::combat::automatic_history_ms( );
		const float limit_sec = float( history_limit_ms ) / 1000.f;
		for ( auto& [pawn_id, target] : m_records )
		{
			for ( auto& rec : target.updates )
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
			for ( const auto& [pawn_id, target] : m_records )
			{
				const auto& records = target.updates;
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
		if ( it == m_records.end( ) || it->second.updates.empty( ) )
		{
			return nullptr;
		}

		for ( auto rit = it->second.updates.rbegin( ); rit != it->second.updates.rend( ); ++rit )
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
		if ( it == m_records.end( ) || it->second.updates.empty( ) )
		{
			return nullptr;
		}

		for ( auto rit = it->second.updates.rbegin( ); rit != it->second.updates.rend( ); ++rit )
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
		if ( it == m_records.end( ) || it->second.updates.empty( ) )
		{
			return std::nullopt;
		}

		for ( auto rit = it->second.updates.rbegin( ); rit != it->second.updates.rend( ); ++rit )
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

		auto& target = it->second;
		result.reserve(target.updates.size() + 1);
		if ( target.live.valid ) result.push_back(&target.live);
		for ( auto& rec : target.updates )
		{
			if ( rec.simulation_time != target.live.simulation_time && rec.is_valid() )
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
		m_count = 0; m_client_tick = 0; m_server_tick = 0; m_client_tick_frac = 0;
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
		}

	}

	shared::shoot_history::eye_candidates shared::shoot_history::get_candidates( ) const
	{
		eye_candidates out{};
		if ( !m_count ) return out;
		const auto add = [ & ]( const ring_entry& entry ) {
			out.entries[ out.count++ ] = { entry.position };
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
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_WeaponType" } ) ).value_or( UINT32_MAX );
		m_ctx.num_bullets = memory::safe_read<int>(
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_nNumBullets" } ) ).value_or( 0 );
		m_ctx.recoil_index = memory::safe_read<float>(
			m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_flRecoilIndex" } ) ).value_or( INFINITY );
		m_ctx.weapon_max_speed = memory::safe_read<float>(
			m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flMaxSpeed" } ) ).value_or( INFINITY );
		m_ctx.valid = true;

		m_pen.prepare( m_ctx.weapon_vdata, m_ctx.weapon );
		if (m_ctx.weapon_type>=cstypes::weapon_type::pistol && m_ctx.weapon_type<=cstypes::weapon_type::lmg) {
			const auto& data=m_pen.get_weapon_data();
			m_ctx.valid=data.valid && m_ctx.item_def_idx!=0 && m_ctx.num_bullets>=1 && m_ctx.num_bullets<=32 &&
				std::isfinite(m_ctx.recoil_index) && m_ctx.recoil_index>=0.f &&
				std::isfinite(m_ctx.weapon_max_speed) && m_ctx.weapon_max_speed>0.f;
			if (data.valid) m_ctx.range=data.range;
		}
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


	std::optional<velocity::game::spread_pattern> shared::calculate_pattern( int seed, float accuracy, float spread, float recoil, int item, int bullets, std::optional<int> supplied_mode ) const
	{
		if ( !m_ctx.valid || !m_ctx.weapon || !velocity::game::combat_bindings_ready() ) return {};
		const auto mode = supplied_mode ? supplied_mode : memory::safe_read<int>(m_ctx.weapon + combat_offset({"C_CSWeaponBase", "m_weaponMode"}));
		if ( !mode || *mode<0 || *mode>1 ) return {};
		return cached_pattern(m_ctx.weapon, seed, accuracy, spread, recoil, item, bullets, *mode);
	}
	math::vector2 shared::calculate_spread( int seed, float accuracy, float spread, float recoil, int item, int bullets ) const
	{
		const auto pattern = calculate_pattern(seed, accuracy, spread, recoil, item, bullets);
		return pattern ? pattern->offsets[0] : math::vector2{INFINITY, INFINITY};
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
		if ( !std::isfinite( m_ctx.range ) || m_ctx.range <= 0.f || m_ctx.range > 32768.f ) return {};
		const bool no_spread = velocity::game::latest_convars( ).weapon_accuracy_nospread.value_or( false ) ||
			( inaccuracy == 0.f && spread == 0.f );
		samples = no_spread ? 1 : std::min( samples, hitchance::samples );
		const auto capsule_start = bone.rotation.rotate_vector( hitbox.mins ) + bone.position;
		const auto capsule_end = bone.rotation.rotate_vector( hitbox.maxs ) + bone.position;

		math::vector3 forward{ }, left{ }, up{ };
		math::helpers::angle_vectors_left( aim_angle, &forward, &left, &up );

		const auto probability = evaluate_shot(samples, 1.f,
			[&](int sample) -> std::optional<velocity::game::spread_pattern> {
				if ( no_spread ) {
					velocity::game::spread_pattern zero; zero.count=m_ctx.num_bullets; return zero;
				}
				return calculate_pattern(sample*hitchance::seed_stride,inaccuracy,spread,m_ctx.recoil_index,m_ctx.item_def_idx,m_ctx.num_bullets);
			},
			[&](int, int, const math::vector2& offset) -> std::optional<float> {
				const auto direction=(forward+left*offset.x+up*offset.y).normalized();
				if ( !finite_vector(direction) ) return {};
				const auto delta=direction*m_ctx.range;
				float fraction=1.f;
				if ( is_capsule ) return ray_vs_capsule(shoot_position,delta,capsule_start,capsule_end,hitbox.radius,fraction) ? 1.f : 0.f;
				auto inverse=bone.rotation; inverse.x=-inverse.x; inverse.y=-inverse.y; inverse.z=-inverse.z;
				return segment_box(inverse.rotate_vector(shoot_position-bone.position),inverse.rotate_vector(delta),
					hitbox.mins,hitbox.maxs,fraction) ? 1.f : 0.f;
			});
		return probability ? std::optional{probability->chance} : std::nullopt;
	}

	std::optional<math::vector3> shared::find_spread_correction( const math::vector3& aim_angle, int tick, const math::vector3& punch ) const
	{
		return find_spread_correction( aim_angle, tick, m_ctx.inaccuracy, m_ctx.spread, m_ctx.recoil_index, punch );
	}

	std::optional<math::vector3> shared::find_spread_correction( const math::vector3& aim_angle, int tick, float inaccuracy, float spread, float recoil, const std::optional<math::vector3>& punch ) const
	{
		if ( !m_ctx.valid || !m_ctx.weapon || tick <= 0 ) return {};
		// When the server disables weapon spread, applying an inverse spread
		// would itself move an otherwise accurate shot away from the target.
		if ( velocity::game::latest_convars( ).weapon_accuracy_nospread.value_or( false ) )
			return math::vector3{ aim_angle.x, aim_angle.y, 0.f };
		if ( !std::isfinite( inaccuracy ) || !std::isfinite( spread ) || !std::isfinite( recoil ) || inaccuracy < 0.f || spread < 0.f ) return {};
		const auto mode = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } ) );
		if ( !mode || *mode < 0 || *mode > 1 ) return {};
		return invert_spread( aim_angle, tick,
			[]( const math::vector3& angles, int shot_tick ) { return velocity::game::native_spread_seed( angles, shot_tick ); },
			[&]( std::uint32_t seed ) { return velocity::game::native_calculate_spread( static_cast<int>( seed ), inaccuracy,
				spread, recoil, m_ctx.item_def_idx, m_ctx.num_bullets, *mode ); }, punch );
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
		const auto impulse=velocity::game::latest_convars().jump_impulse;
		return impulse ? jump_inaccuracy(vertical_speed,jump_initial,jump_apex,*impulse).value_or(INFINITY) : INFINITY;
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
		if ( !tick || std::int64_t(*tick)-m_last_shoot_tick < 2 ) return false;
		const auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
		const auto client_tick = base ? base->m_client_tick : *tick;
		if ( m_ctx.weapon_type == cstypes::weapon_type::knife )
		{
			const auto next = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick" } ) );
			if ( !next ) return false;
			const auto secondary = memory::safe_read<int>( m_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextSecondaryAttackTick" } ) );
			return secondary && ( client_tick >= *next || client_tick >= *secondary );
		}
		const auto next=memory::safe_read<int>(m_ctx.weapon+combat_offset({"C_BasePlayerWeapon","m_nNextPrimaryAttackTick"}));
		if (!next) return false;
		const auto cycle=m_ctx.weapon_vdata ? memory::safe_read<float>(m_ctx.weapon_vdata+combat_offset({"CCSWeaponBaseVData","m_flCycleTime"})) : std::nullopt;
		return primary_ready(client_tick,*next,*tick,m_last_shoot_tick,m_ctx.current_time,m_last_fire_time,cycle);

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
		if ((*flags & 1u)!=0) {
			const auto stationary=get_inaccuracy_at_velocity(pawn->object,{});
			// Plaguecheat 0x2b0915 (0x668f48): 0.025 deg in radians tolerance avoids
			// 1-ULP float jitter rejecting stationary/sliding max-accuracy shots.
			constexpr float max_acc_tolerance = 0.0004363323f;
			if (!std::isfinite(stationary) || stationary<0.f || inaccuracy > stationary + max_acc_tolerance) return false;
		}
		float apex = 0.f, penalty = 0.f;
		if ( !( *flags & 1 ) )
		{
			const auto air = memory::safe_read<float>( m_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyJumpApex" } ) );
			const auto current = memory::safe_read<float>( m_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_fAccuracyPenalty" } ) );
			if ( !air || !current ) return false;
			apex = *air; penalty = *current;
		}
		return maximum_accuracy( ( *flags & 1 ) != 0, ( *flags & 2 ) != 0,
			m_ctx.weapon_type == cstypes::weapon_type::sniper, m_ctx.is_scoped,
			local->velocity.length_2d( ), m_ctx.weapon_max_speed, inaccuracy, apex, penalty );
	}

	bool shared::ray_vs_capsule( const math::vector3& ray_origin, const math::vector3& ray_dir,
								 const math::vector3& capsule_a, const math::vector3& capsule_b,
								 float radius, float& out_fraction ) const
	{
		return segment_capsule( ray_origin, ray_dir, capsule_a, capsule_b, radius, out_fraction );
	}

	void shared::apply_backtrack( proto::input_history_entry& entry, const lagcomp::record& rec, int target_ent_index )
	{
		if ( rec.current_pose || rec.extrapolated ) return;
		constexpr float tick_interval = 0.015625f;
		const auto time = split_record_time(rec.simulation_time, tick_interval);
		if ( !time && !rec.render_clock.valid ) return;

		math::vector3 head_pos{};
		const auto hitboxes = velocity::game::query_hitboxes( rec.game_scene_node );
		const auto head = std::find_if( hitboxes.begin(), hitboxes.end(), [](const auto& box) { return box.index == 0; } );
		const bool have_head = head != hitboxes.end() && head->bone >= 0 && head->bone < rec.bone_count;
		if ( have_head ) head_pos = rec.bones[head->bone].position;

		if ( rec.render_clock.valid )
		{
			// Restore the exact render/interp clock that produced rec.bones instead of
			// stamping m_flSimulationTime + 1 with wiped sv_interp (which drifts 1-2 ticks
			// ahead of the interpolated bone_cache captured on packet arrival).
			if ( rec.render_clock.has_render_tick ) entry.set_render_tick_count( rec.render_clock.render_tick );
			if ( rec.render_clock.has_render_frac ) entry.set_render_tick_fraction( rec.render_clock.render_frac );
			if ( rec.render_clock.cl_interp && entry.mutable_cl_interp( ) )
				*entry.mutable_cl_interp( ) = *rec.render_clock.cl_interp;
			else if ( entry.has_cl_interp( ) && entry.mutable_cl_interp( ) )
				entry.mutable_cl_interp( )->set_frac( 0.f );
			if ( rec.render_clock.sv_interp0 && entry.mutable_sv_interp0( ) )
				*entry.mutable_sv_interp0( ) = *rec.render_clock.sv_interp0;
			else if ( entry.has_sv_interp0( ) && entry.mutable_sv_interp0( ) ) {
				entry.mutable_sv_interp0( )->set_src_tick( -1 );
				entry.mutable_sv_interp0( )->set_dst_tick( -1 );
				entry.mutable_sv_interp0( )->set_frac( 0.f );
			}
			if ( rec.render_clock.sv_interp1 && entry.has_sv_interp1( ) && entry.mutable_sv_interp1( ) )
				*entry.mutable_sv_interp1( ) = *rec.render_clock.sv_interp1;
			else if ( entry.has_sv_interp1( ) && entry.mutable_sv_interp1( ) ) {
				entry.mutable_sv_interp1( )->set_src_tick( -1 );
				entry.mutable_sv_interp1( )->set_dst_tick( -1 );
				entry.mutable_sv_interp1( )->set_frac( 0.f );
			}
		}
		else if ( time )
		{
			write_record_time( entry, *time );
		}

		if ( target_ent_index > 0 ) entry.set_target_ent_index( target_ent_index );

		if ( auto* abs_pos = entry.mutable_target_abs_pos_check( ) )
		{
			abs_pos->set_x( rec.origin.x );
			abs_pos->set_y( rec.origin.y );
			abs_pos->set_z( rec.origin.z );
		}

		if ( auto* abs_ang = entry.mutable_target_abs_ang_check( ) )
		{
			abs_ang->set_x( rec.rotation.x );
			abs_ang->set_y( rec.rotation.y );
			abs_ang->set_z( rec.rotation.z );
		}

		if ( have_head )
		{
			if ( auto* position = entry.mutable_target_head_pos_check( ) )
			{
				position->set_x( head_pos.x ); position->set_y( head_pos.y ); position->set_z( head_pos.z );
			}
		}
	}

} // namespace features::combat
