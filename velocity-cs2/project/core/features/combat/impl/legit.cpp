#include <core/features/combat/legit.hpp>
#include <core/rendering/context.hpp>
#include <core/features/combat/combat.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/atomic_snapshot.hpp>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <numbers>
#include <unordered_map>

namespace features::combat {
	namespace {
		using namespace velocity::game;
		struct weapon_options {
			bool aim{}, silent_aim{}, recoil_control{}, standalone{}, trigger{}, head_only{}, trigger_autostop{}, autowall{}, anti_preaim{};
			bool only_while_firing{}, air_check{}, scope_only{};
			unsigned hitgroups{}, priority_hitgroup{};
			int fov_mode{}, spread_mode{}, rcs_start_shot{};
			float fov{}, silent_fov{}, deadzone{}, smooth{}, smooth_curve{};
			float backtrack_sec{}, reaction_delay{}, kill_delay{};
			float anti_preaim_delay{}, anti_preaim_fov{};
			float rcs_pitch{}, rcs_yaw{};
			float delay{}, hitchance{}, min_damage{};
		};
		struct legit_options {
			bool remove_recoil{};
			std::array<weapon_options, settings::combat::legitbot::k_group_count> weapons{};
		};
		atomic_snapshot<legit_options> published;
		std::atomic<bool> master_enabled{};
		struct recoil_view {
			std::uint64_t owner{};
			std::chrono::steady_clock::time_point time{};
			math::vector3 offset{};
		};
		atomic_snapshot<recoil_view> recoil_camera;

		math::vector3 angle_delta( const math::vector3& to, const math::vector3& from )
		{
			return {std::remainder(to.x - from.x, 360.f), std::remainder(to.y - from.y, 360.f), 0.f};
		}

		bool finite( const math::vector3& value )
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
		}

		math::vector3 sane_angle( const math::vector3& value )
		{
			return {std::clamp(value.x, -89.f, 89.f), std::remainder(value.y, 360.f), 0.f};
		}

		unsigned hitgroup_mask( int group )
		{
			switch ( group )
			{
				case 1: case 8: return 1u << 0;
				case 2: return 1u << 1;
				case 3: return 1u << 2;
				case 4: case 5: return 1u << 3;
				case 6: case 7: return 1u << 4;
				default: return 0;
			}
		}

		bool permitted_hit( const shared::penetration::result& result, const weapon_options& config )
		{
			return !result.penetrated || (config.autowall && result.damage >= config.min_damage);
		}

		struct trigger_hit {
			std::uint32_t handle{};
			float distance{};
			hitbox_entry hitbox;
			bone_data pose;
		};

		legit_plan plan_aim( const math::vector3& view, const std::optional<math::vector3>& target, const std::optional<math::vector3>& punch, const weapon_options& config, bool attack, bool manual_fire, bool silent_only )
		{
			legit_plan result;
			result.attack = attack;
			if ( !config.aim || !target )
			{
				return result;
			}

			const bool recoil = (config.recoil_control || config.standalone) && punch && finite( *punch );
			const auto desired = sane_angle( *target );
			const auto delta = angle_delta( desired, view );
			const float delta_deg = delta.length_2d( );

			// Silent aim: write exact shot angles to input_history when firing without pulling camera
			if ( silent_only )
			{
				if ( manual_fire || attack )
				{
					result.shot_angles = sane_angle( desired - ( recoil ? *punch : math::vector3{} ) );
				}
				return result;
			}

			// Deadzone: stop micro-pulling once crosshair is already within the deadzone radius
			if ( config.deadzone > 0.f && delta_deg <= config.deadzone )
			{
				if ( recoil )
				{
					const auto compensated = sane_angle( view - *punch );
					result.camera = compensated;
					if ( manual_fire && !attack ) result.shot_angles = compensated;
				}
				return result;
			}

			const auto distance = std::clamp( delta_deg / 10.f, 0.f, 1.f );
			const auto factor = config.smooth > 1.f
				? std::clamp( ( 0.65f + 0.35f * distance ) / config.smooth, 0.01f, 1.f )
				: 1.f;
			math::vector3 step = delta * factor;

			// Organic curve humanization: slight perpendicular arc scaled by sin(pi * distance)
			if ( config.smooth_curve > 0.01f && config.smooth > 0.f && delta_deg > 0.35f )
			{
				const float arc = std::sin( distance * std::numbers::pi_v<float> ) * config.smooth_curve * 0.28f;
				const float sign = ( delta.y >= 0.f ) ? 1.f : -1.f;
				step.x += ( -delta.y * sign ) * factor * arc;
				step.y += (  delta.x * sign ) * factor * arc;
			}

			const auto corrected = sane_angle( view + step - ( recoil ? *punch : math::vector3{} ) );
			if ( recoil || angle_delta( corrected, view ).length_sqr( ) > .000001f )
			{
				result.camera = corrected;
			}
			if ( recoil && manual_fire && !attack )
			{
				result.shot_angles = corrected;
			}

			return result;
		}

		struct command_state {
			std::uint64_t owner{};
			std::uintptr_t weapon{};
			int sequence{-1};
			std::uint32_t pending_target{};
			float pending_since{};
			std::uint32_t active_aim_target{};
			float aim_target_since{};
			float target_switch_until{};
			recoil_state recoil{};
			std::unordered_map<std::uint32_t, float> visible_since{};
			math::vector3 prev_view{};
			bool has_prev_view{};
			std::uint32_t occluded_handle{};
			float occluded_dwell_since{};
		};

		float steady_time_sec()
		{
			using namespace std::chrono;
			static const auto start = steady_clock::now();
			return duration<float>(steady_clock::now() - start).count();
		}
	}

	void publish_legit_settings()
	{
		legit_options options;
		options.remove_recoil = settings::g_misc.m_removals.recoil.value;
		const auto& cfg = settings::g_combat.m_legitbot;
		if ( cfg.enabled.value )
		{
			for ( std::size_t i = 0; i < options.weapons.size(); ++i )
			{
				const auto& in = cfg.groups[i];
				auto& out = options.weapons[i];
				out.aim = in.aimbot.value && std::isfinite(in.fov.value);
				out.silent_aim = out.aim && in.silent_aim.value;
				out.recoil_control = out.aim && in.rcs.value;
				out.standalone = in.standalone_rcs.value;
				out.trigger = in.triggerbot.value;
				out.head_only = in.trigger_head_only.value;
				out.trigger_autostop = in.trigger_autostop.value;
				out.spread_mode = std::clamp(in.spread_mode.value, 0, 2);
				out.autowall = in.autowall.value;
				out.only_while_firing = in.only_while_firing.value;
				out.air_check = in.air_check.value;
				out.scope_only = in.scope_only.value;
				const int hitgroup_count = std::size(in.hitboxes.values);
				for ( int bit = 0; bit < hitgroup_count; ++bit )
					if ( in.hitboxes.values[bit] ) out.hitgroups |= 1u << bit;
				const int priority = in.priority_group.value;
				if ( priority > 0 && priority <= hitgroup_count )
					out.priority_hitgroup = 1u << (priority - 1);
				out.fov = out.aim ? std::clamp(in.fov.value, .5f, 30.f) : 0.f;
				out.silent_fov = out.silent_aim ? std::clamp(in.silent_fov.value, .5f, 10.f) : 0.f;
				out.deadzone = std::clamp(in.deadzone.value, 0.f, 3.f);
				out.fov_mode = std::clamp(in.fov_mode.value, 0, 1);
				out.smooth = std::clamp(in.smooth.value, 0, 100);
				out.smooth_curve = std::clamp(in.smooth_curve.value, 0, 100) / 100.f;
				out.backtrack_sec = std::clamp(in.backtrack_ms.value, 0, 200) / 1000.f;
				out.reaction_delay = std::clamp(in.reaction_delay.value, 0, 250) / 1000.f;
				out.kill_delay = std::clamp(in.kill_delay.value, 0, 500) / 1000.f;
				out.anti_preaim = in.anti_preaim.value;
				out.anti_preaim_delay = std::clamp(in.anti_preaim_delay.value, 0, 300) / 1000.f;
				out.anti_preaim_fov = std::clamp(in.anti_preaim_fov.value, 1.f, 18.f);
				out.rcs_pitch = std::clamp(in.rcs_pitch.value, 0, 100) / 100.f;
				out.rcs_yaw = std::clamp(in.rcs_yaw.value, 0, 100) / 100.f;
				out.rcs_start_shot = std::clamp(in.rcs_start_shot.value, 1, 5);
				out.delay = std::clamp(in.trigger_delay.value, 0, 250) / 1000.f;
				out.hitchance = std::clamp(in.trigger_hitchance.value, 0, 100) / 100.f;
				out.min_damage = std::clamp(in.min_damage.value, 1, 125);
			}
			published.publish(options);
		}
		master_enabled.store(cfg.enabled.value, std::memory_order_release);
	}

	math::vector3 legit_recoil_camera( const std::uint64_t owner )
	{
		const std::optional<recoil_view> value = recoil_camera.read( );
		if ( !legit_enabled( ) || !value || value->owner != owner || std::chrono::steady_clock::now( ) - value->time > std::chrono::milliseconds( 100 ) ) return {};

		return value->offset;
	}

	bool legit_enabled()
	{
		return master_enabled.load(std::memory_order_acquire);
	}

	legit_plan plan_legit_command( native_command& command, const local_player& local, const entity_view& entities, const entity_record& pawn, const entity_record& controller, const math::vector3& view, const std::optional<legit_shot_view>& shot_view, std::uint64_t physical_buttons )
	{
		static thread_local command_state state;
		recoil_camera.publish( recoil_view{} );
		const auto settings = published.read();
		const auto& weapon = g_shared.ctx();
		const auto first_weapon = cstypes::weapon_type::pistol;
		const auto last_weapon = cstypes::weapon_type::lmg;
		if ( !legit_enabled() || !settings || !weapon.valid || weapon.weapon_type < first_weapon ||
			 weapon.weapon_type > last_weapon || local.in_cinematic || local.in_freezetime ||
			 !finite(view) || (physical_buttons & cstypes::command_buttons::in_use) )
		{
			state = {};
			return {};
		}
		if ( state.owner != local.identity() || state.weapon != weapon.weapon || command.number < state.sequence )
		{
			state = {};
		}
		else if ( std::int64_t(command.number) - state.sequence != 1 )
		{
			state.recoil = {};
		}
		state.owner = local.identity();
		state.weapon = weapon.weapon;
		state.sequence = command.number;

		const auto& config = settings->weapons[weapon.weapon_type - first_weapon];
		const bool seed_mode = (config.spread_mode == 1);
		const bool nospread_mode = (config.spread_mode == 2);
		if ( !config.aim && !config.recoil_control && !config.standalone && !config.trigger && !config.anti_preaim && !nospread_mode )
		{
			state = {};
			return {};
		}
		const bool menu_open = velocity::menu_open( );
		const bool manual_fire = !menu_open && ((physical_buttons | command.buttons.value) & cstypes::command_buttons::in_attack) != 0;
		const std::optional<math::vector3> native_punch = shot_view
			? native_shot_punch( pawn.object, shot_view->tick, shot_view->fraction ) : native_aim_punch( pawn.object );
		const math::vector3 punch = native_punch && finite( *native_punch ) ? *native_punch : math::vector3{};
		const math::vector3 rcs_punch{ punch.x * config.rcs_pitch, punch.y * config.rcs_yaw, 0.f };
		const int shots_fired = memory::safe_read<int>( pawn.object + combat_offset( { "C_CSPlayerPawn", "m_iShotsFired" } ) ).value_or( 0 );
		const bool rcs_shot_ready = shots_fired + 1 >= config.rcs_start_shot;
		const bool control_recoil = manual_fire && rcs_shot_ready && (config.recoil_control || config.standalone) && native_punch && finite( *native_punch );
		const math::vector3 aim_reference = sane_angle( view + (control_recoil && state.recoil.tracking ? state.recoil.previous : math::vector3{}) );
		const auto finish = [&]( bool attack, const std::optional<math::vector3>& target = std::nullopt, bool use_silent = false ) {
			const bool primary = control_recoil && config.recoil_control && config.aim && target.has_value( );
			const bool standalone = control_recoil && config.standalone && !primary;
			const math::vector3 previous = state.recoil.tracking ? state.recoil.previous : math::vector3{};
			const bool releasing = state.recoil.tracking && !manual_fire && settings->remove_recoil;
			const math::vector3 reference = sane_angle( view + (primary || standalone || releasing ? previous : math::vector3{}) );
			weapon_options aim_config = config;
			aim_config.recoil_control = primary;
			aim_config.standalone = false;
			legit_plan result = plan_aim( reference, target, primary ? std::optional{rcs_punch} : std::nullopt, aim_config, attack, manual_fire, use_silent );
			if ( primary || standalone ) ( void )state.recoil.update( rcs_punch, manual_fire, true );
			else if ( !control_recoil ) state.recoil = {};
			if ( standalone )
			{
				result.camera = sane_angle( result.camera.value_or( reference ) - rcs_punch );
			}
			if ( releasing && !result.camera ) result.camera = reference;
			if ( (primary || standalone || releasing) && result.camera && !use_silent )
			{
				result.shot_angles = result.camera;
			}
			if ( control_recoil && state.recoil.tracking )
				recoil_camera.publish( recoil_view{ local.identity( ), std::chrono::steady_clock::now( ), state.recoil.previous } );

			return result;
		};

		if ( menu_open )
		{
			state.pending_target = 0;
			return finish( false );
		}

		// Local checks: air check & sniper scope-only check
		const auto pawn_flags = memory::safe_read<std::uint32_t>( pawn.object + combat_offset( { "C_BaseEntity", "m_fFlags" } ) ).value_or( 1u );
		const bool air_blocked = config.air_check && !( pawn_flags & 1u );
		const bool scope_blocked = config.scope_only && weapon.weapon_type == cstypes::weapon_type::sniper && !weapon.is_scoped;
		const bool fire_gate_blocked = config.only_while_firing && !manual_fire;

		const auto reload_off = combat_offset( { "C_CSWeaponBase", "m_bInReload" } );
		const auto clip_off = combat_offset( { "C_BasePlayerWeapon", "m_iClip1" } );
		const auto reload = ( config.aim && reload_off ) ? memory::safe_read<std::uint8_t>( weapon.weapon + reload_off ) : std::nullopt;
		const auto clip = ( config.aim && clip_off ) ? memory::safe_read<int>( weapon.weapon + clip_off ) : std::nullopt;
		const bool not_reloading = !reload_off || ( reload && !*reload );
		const bool has_ammo = !clip_off || ( clip && *clip > 0 );
		const bool aim = config.aim && !air_blocked && !scope_blocked && !fire_gate_blocked &&
			( config.hitgroups || config.priority_hitgroup ) && not_reloading && has_ammo;
		const bool trigger = config.trigger && !air_blocked && !scope_blocked &&
			shot_view && finite(shot_view->angles) && native_punch && finite(*native_punch) &&
			local.current_time && std::isfinite(*local.current_time);
		const bool anti_preaim_active = config.anti_preaim;
		const bool manual_nospread = nospread_mode && manual_fire && shot_view && finite(shot_view->angles);
		if ( !aim && !trigger && !anti_preaim_active && !manual_nospread )
		{
			state.pending_target = 0;
			return finish(false);
		}

		const auto layout = current_player_bindings();
		const auto immunity = combat_offset({"C_CSPlayerPawn", "m_bGunGameImmunity"});
		const auto eye = g_shared.get_eye_position(pawn.object);
		const auto range = weapon.range - 1.f;
		if ( !layout || !immunity || !finite(eye) || eye.length_sqr() < 1.f ||
			 !std::isfinite(range) || range <= 0.f || range > 100000.f )
		{
			state.pending_target = 0;
			return finish(false);
		}

		const auto bullet_angles = sane_angle((trigger ? shot_view->angles : view) + punch);
		math::vector3 forward{}, left{}, up{};
		math::helpers::angle_vectors_left(bullet_angles, &forward, &left, &up);
		const auto no_spread = latest_convars().weapon_accuracy_nospread.value_or(false);
		const bool need_spread = (trigger && (seed_mode || nospread_mode || config.hitchance > 0.f)) || manual_nospread;
		const auto inaccuracy = no_spread ? std::optional{0.f} :
			(need_spread ? native_weapon_inaccuracy(weapon.weapon, true) : std::nullopt);
		const auto spread = no_spread ? std::optional{0.f} :
			(need_spread ? native_weapon_spread(weapon.weapon) : std::nullopt);

		const auto apply_nospread_if_needed = [&]( legit_plan& plan ) {
			if ( !nospread_mode || no_spread || !shot_view || !inaccuracy || !spread ) return;
			if ( !plan.attack && !manual_fire ) return;
			if ( !g_shared.can_shoot(&command, controller.object) ) return;
			const math::vector3 base_ang = plan.shot_angles.value_or(plan.camera.value_or(shot_view->angles));
			const math::vector3 desired_bullet = sane_angle(base_ang + punch);
			const auto corrected = g_shared.find_spread_correction(
				desired_bullet, shot_view->tick, *inaccuracy, *spread, weapon.recoil_index);
			if ( corrected && finite(*corrected) )
			{
				plan.shot_angles = math::vector3{
					std::clamp(corrected->x - punch.x, -89.f, 89.f),
					std::remainder(corrected->y - punch.y, 360.f),
					corrected->z
				};
			}
		};

		const bool revolver = weapon.item_def_idx == 64;
		const bool secondary = revolver && no_spread;
		const math::vector3 nominal_forward = forward;
		bool test_trigger = trigger;
		if ( seed_mode && trigger && !no_spread )
		{
			const auto seed = native_spread_seed(shot_view->angles, shot_view->tick);
			if ( seed && inaccuracy && spread )
			{
				const auto offset = g_shared.calculate_spread(static_cast<int>(*seed), *inaccuracy, *spread,
					weapon.recoil_index, weapon.item_def_idx, weapon.num_bullets);
				forward = (forward + left * offset.x + up * offset.y).normalized();
				test_trigger = finite(forward) && forward.length_sqr() > .9f;
			}
			else test_trigger = false;
		}

		std::optional<math::vector3> desired_aim;
		std::optional<math::vector3> priority_aim;
		std::uint32_t desired_aim_handle{};
		std::uint32_t priority_aim_handle{};
		std::optional<float> desired_aim_bt;
		std::optional<float> priority_aim_bt;
		float best_fov = config.fov;
		float best_priority_fov = config.fov;
		std::optional<trigger_hit> target;
		std::optional<float> trigger_bt;
		std::optional<math::vector3> seed_shot_angles;
		std::optional<std::uint32_t> delay_target;
		bool any_nominal_trigger_target = false;
		const float repel_fov = std::clamp(config.anti_preaim_fov, 1.f, 18.f);
		bool has_visible_threat = false;
		float best_occluded_fov = repel_fov;
		std::optional<math::vector3> occluded_angle;
		std::uint32_t occluded_enemy_handle{};
		const float clock_now = steady_time_sec();
		const float now_time = (local.current_time && std::isfinite(*local.current_time) && *local.current_time > 0.f)
			? *local.current_time
			: clock_now;
		const float view_move_deg = state.has_prev_view ? angle_delta(view, state.prev_view).length_2d() : 0.f;
		state.prev_view = view;
		state.has_prev_view = true;
		for ( const auto& slot : entities.player_slots() )
		{
			if ( !slot.object || slot.handle == controller.handle ||
				 memory::safe_read<std::uintptr_t>(slot.object) != layout->controller_vtable ) continue;
			const auto handle = memory::safe_read<std::uint32_t>(slot.object + layout->pawn_handle);
			const auto enemy = handle && *handle != pawn.handle ? entities.by_handle(*handle) : std::nullopt;
			if ( !enemy || memory::safe_read<std::uintptr_t>(enemy->object) != layout->pawn_vtable ||
				 memory::safe_read<std::uint8_t>(enemy->object + layout->life) != 0 ||
				 memory::safe_read<int>(enemy->object + layout->health).value_or(0) <= 0 ||
				 memory::safe_read<std::uint8_t>(enemy->object + immunity) != 0 ) continue;
			const auto team = memory::safe_read<std::uint8_t>(enemy->object + layout->team).value_or(0);
			if ( (team != 2 && team != 3) || (local.team_mode && team == local.team) ) continue;
			shared::lagcomp::record record;
			if ( !record.setup(enemy->object) || (record.origin - eye).length_sqr() > range * range ) continue;
			record.pawn_handle = enemy->handle;
			record.current_pose = true;

			const auto context = g_shared.pen().prepare_target(enemy->object, &record);
			if ( anti_preaim_active && !manual_fire )
			{
				float closest_ang = 999.f;
				math::vector3 closest_angle{};
				bool found_pt = false;
				bool any_direct_vis = false;
				for ( const auto& hitbox : context.hitboxes )
				{
					if ( hitbox.bone < 0 || hitbox.bone >= record.bone_count ) continue;
					const int hg = hitgroup_from_hitbox(hitbox.index);
					if ( hg != 1 && hg != 2 && hg != 3 ) continue;
					const auto& pose = record.bones[hitbox.bone];
					const auto center = (hitbox.mins + hitbox.maxs) * .5f;
					const auto pt = pose.position + (hitbox.translation_only ? center : pose.rotation.rotate_vector(center));
					if ( !finite(pt) ) continue;
					const auto ang = math::helpers::calculate_angle(eye, pt);
					const float d = angle_delta(ang, view).length_2d();
					if ( !std::isfinite(d) ) continue;
					if ( d < closest_ang )
					{
						closest_ang = d;
						closest_angle = ang;
						found_pt = true;
					}
					if ( d < std::max(repel_fov + 6.f, 20.f) && !any_direct_vis )
					{
						shared::penetration::result vis_res;
						const bool hit = g_shared.pen().run(eye, pt, context, pawn.object, local.team, vis_res);
						if ( hit && !vis_res.penetrated )
						{
							any_direct_vis = true;
						}
					}
				}
				if ( any_direct_vis )
				{
					has_visible_threat = true;
					auto& first_vis = state.visible_since[enemy->handle];
					if ( first_vis <= 0.f || now_time < first_vis ) first_vis = now_time;
				}
				else if ( found_pt && closest_ang < best_occluded_fov )
				{
					best_occluded_fov = closest_ang;
					occluded_angle = closest_angle;
					occluded_enemy_handle = enemy->handle;
				}
			}
			if ( aim )
			{
				bool any_visible_this_tick = false;
				const float now_t = now_time;
				for ( const auto& hitbox : context.hitboxes )
				{
					const auto group = hitgroup_mask(hitgroup_from_hitbox(hitbox.index));
					const bool priority = (config.priority_hitgroup & group) != 0;
					if ( (!priority && !(config.hitgroups & group)) ||
						 hitbox.bone < 0 || hitbox.bone >= record.bone_count ) continue;
					const auto& pose = record.bones[hitbox.bone];
					const auto center = (hitbox.mins + hitbox.maxs) * .5f;
					const auto point = pose.position + (hitbox.translation_only ? center : pose.rotation.rotate_vector(center));
					if ( !finite(point) ) continue;
					const auto angle = math::helpers::calculate_angle(eye, point);
					float fov = angle_delta(angle, aim_reference).length_2d();
					if ( config.fov_mode == 1 )
					{
						// Hitbox-surface FOV: subtract capsule angular radius so close hitboxes don't get skipped
						const float dist = (point - eye).length();
						const float hb_rad = std::max( hitbox.radius, (hitbox.maxs - hitbox.mins).length() * 0.25f );
						if ( dist > 1.0f && std::isfinite(hb_rad) && hb_rad > 0.0f )
						{
							const float ang_rad = std::atan2(hb_rad, dist) * (180.0f / std::numbers::pi_v<float>);
							fov = std::max(0.0f, fov - ang_rad);
						}
					}
					auto& best = priority ? best_priority_fov : best_fov;
					if ( !std::isfinite(fov) || fov >= best ) continue;
					shared::penetration::result result;
					if ( !g_shared.pen().run(eye, point, context, pawn.object, local.team, result) ||
						 !permitted_hit(result, config) ) continue;
					if ( config.anti_preaim && result.penetrated ) continue;
					if ( !result.penetrated ) any_visible_this_tick = true;
					const auto allowed = priority ? config.priority_hitgroup : config.hitgroups;
					if ( !(allowed & hitgroup_mask(result.hitgroup)) ) continue;
					if ( config.anti_preaim )
					{
						auto& first_vis = state.visible_since[enemy->handle];
						if ( first_vis <= 0.f || now_t < first_vis ) first_vis = now_t;
						if ( now_t - first_vis < config.anti_preaim_delay ) continue;
					}
					best = fov;
					if ( priority )
					{
						priority_aim = angle;
						priority_aim_handle = enemy->handle;
						priority_aim_bt.reset();
					}
					else
					{
						desired_aim = angle;
						desired_aim_handle = enemy->handle;
						desired_aim_bt.reset();
					}
				}
				// Legit backtrack scan: also check historical records within backtrack_sec
				if ( config.backtrack_sec > 0.005f && now_time > 0.f )
				{
					const auto bt_records = g_shared.lc().get_valid_records(enemy->object);
					for ( std::size_t ri = 1; ri < bt_records.size(); ++ri )
					{
						auto* bt_rec = bt_records[ri];
						if ( !bt_rec || !bt_rec->valid || bt_rec->current_pose ) continue;
						const float age = now_time - bt_rec->simulation_time;
						if ( age < 0.001f || age > config.backtrack_sec ) continue;
						const auto bt_ctx = g_shared.pen().prepare_target(enemy->object, bt_rec);
						for ( const auto& hitbox : bt_ctx.hitboxes )
						{
							const auto group = hitgroup_mask(hitgroup_from_hitbox(hitbox.index));
							const bool priority = (config.priority_hitgroup & group) != 0;
							if ( (!priority && !(config.hitgroups & group)) ||
								 hitbox.bone < 0 || hitbox.bone >= bt_rec->bone_count ) continue;
							const auto& pose = bt_rec->bones[hitbox.bone];
							const auto center = (hitbox.mins + hitbox.maxs) * .5f;
							const auto point = pose.position + (hitbox.translation_only ? center : pose.rotation.rotate_vector(center));
							if ( !finite(point) ) continue;
							const auto angle = math::helpers::calculate_angle(eye, point);
							const float fov = angle_delta(angle, aim_reference).length_2d();
							auto& best = priority ? best_priority_fov : best_fov;
							if ( !std::isfinite(fov) || fov >= best ) continue;
							shared::penetration::result res;
							if ( !g_shared.pen().run(eye, point, bt_ctx, pawn.object, local.team, res) ||
								 !permitted_hit(res, config) ) continue;
							if ( config.anti_preaim && res.penetrated ) continue;
							const auto allowed = priority ? config.priority_hitgroup : config.hitgroups;
							if ( !(allowed & hitgroup_mask(res.hitgroup)) ) continue;
							best = fov;
							if ( priority )
							{
								priority_aim = angle;
								priority_aim_handle = enemy->handle;
								priority_aim_bt = bt_rec->simulation_time;
							}
							else
							{
								desired_aim = angle;
								desired_aim_handle = enemy->handle;
								desired_aim_bt = bt_rec->simulation_time;
							}
						}
					}
				}
				if ( config.anti_preaim && !any_visible_this_tick )
				{
					state.visible_since.erase(enemy->handle);
				}
			}
			bool nominal_hits_enemy = false;
			if ( trigger && ( seed_mode || config.trigger_autostop || ( revolver && !secondary ) ) )
			{
				shared::penetration::result result;
				if ( g_shared.pen().run(eye, eye + nominal_forward * range, context, pawn.object, local.team, result) &&
					 permitted_hit(result, config) && (!config.head_only || result.hitgroup == 1) )
				{
					nominal_hits_enemy = true;
					any_nominal_trigger_target = true;
					if ( seed_mode || ( revolver && !secondary ) )
						delay_target = enemy->handle;
				}
			}
			if ( test_trigger )
			{
				shared::penetration::result result;
				bool hit_seed = g_shared.pen().run(eye, eye + forward * range, context, pawn.object, local.team, result) &&
					permitted_hit(result, config) && (!config.head_only || result.hitgroup == 1);
				std::optional<math::vector3> matched_angles;

				// Fast seed search: CS2 quantizes spread seeds in 0.5-deg angle buckets.
				// When the crosshair is on target but the current tick's seed misses,
				// probe adjacent 0.5-deg buckets via input_history shot_angles (no camera snap).
				if ( !hit_seed && seed_mode && !no_spread && nominal_hits_enemy && inaccuracy && spread )
				{
					const float base_p = shot_view->angles.x;
					const float base_y = shot_view->angles.y;
					const float bp = std::floor(base_p * 2.f);
					const float by = std::floor(base_y * 2.f);
					const float p_opts[3]{
						base_p,
						std::clamp((bp + 1.f) * .5f + 0.01f, -89.f, 89.f),
						std::clamp(bp * .5f - 0.01f, -89.f, 89.f)
					};
					const float y_opts[3]{
						base_y,
						std::remainder((by + 1.f) * .5f + 0.01f, 360.f),
						std::remainder(by * .5f - 0.01f, 360.f)
					};
					for ( int pi = 0; pi < 3 && !hit_seed; ++pi )
					{
						for ( int yi = 0; yi < 3 && !hit_seed; ++yi )
						{
							if ( pi == 0 && yi == 0 ) continue;
							const math::vector3 cand{ p_opts[pi], y_opts[yi], 0.f };
							const auto cand_seed = native_spread_seed(cand, shot_view->tick);
							if ( !cand_seed ) continue;
							const auto offset = g_shared.calculate_spread(static_cast<int>(*cand_seed), *inaccuracy, *spread,
								weapon.recoil_index, weapon.item_def_idx, weapon.num_bullets);
							math::vector3 cf{}, cl{}, cu{};
							math::helpers::angle_vectors_left(sane_angle(cand + punch), &cf, &cl, &cu);
							const auto dir = (cf + cl * offset.x + cu * offset.y).normalized();
							if ( !finite(dir) || dir.length_sqr() <= .9f ) continue;
							shared::penetration::result cand_res;
							if ( g_shared.pen().run(eye, eye + dir * range, context, pawn.object, local.team, cand_res) &&
								 permitted_hit(cand_res, config) && (!config.head_only || cand_res.hitgroup == 1) )
							{
								result = cand_res;
								matched_angles = cand;
								hit_seed = true;
							}
						}
					}
				}

				if ( hit_seed )
				{
					const auto hitbox = std::ranges::find(context.hitboxes, result.hitbox, &hitbox_entry::index);
					if ( hitbox != context.hitboxes.end() && hitbox->bone >= 0 && hitbox->bone < record.bone_count )
					{
						const auto& pose = record.bones[hitbox->bone];
						const auto distance = (pose.position - eye).length_sqr();
						if ( !target || distance < target->distance )
						{
							target = trigger_hit{enemy->handle, distance, *hitbox, pose};
							seed_shot_angles = matched_angles;
							trigger_bt.reset();
						}
					}
				}
				else if ( config.backtrack_sec > 0.005f && now_time > 0.f )
				{
					// Triggerbot backtrack check on historical records within backtrack_sec
					const auto bt_records = g_shared.lc().get_valid_records(enemy->object);
					for ( std::size_t ri = 1; ri < bt_records.size(); ++ri )
					{
						auto* bt_rec = bt_records[ri];
						if ( !bt_rec || !bt_rec->valid || bt_rec->current_pose ) continue;
						const float age = now_time - bt_rec->simulation_time;
						if ( age < 0.001f || age > config.backtrack_sec ) continue;
						const auto bt_ctx = g_shared.pen().prepare_target(enemy->object, bt_rec);
						shared::penetration::result bt_res;
						if ( !g_shared.pen().run(eye, eye + forward * range, bt_ctx, pawn.object, local.team, bt_res) ||
							 !permitted_hit(bt_res, config) || (config.head_only && bt_res.hitgroup != 1) ) continue;
						const auto hitbox = std::ranges::find(bt_ctx.hitboxes, bt_res.hitbox, &hitbox_entry::index);
						if ( hitbox == bt_ctx.hitboxes.end() || hitbox->bone < 0 || hitbox->bone >= bt_rec->bone_count ) continue;
						const auto& pose = bt_rec->bones[hitbox->bone];
						const auto distance = (pose.position - eye).length_sqr();
						if ( !target || distance < target->distance )
						{
							target = trigger_hit{enemy->handle, distance, *hitbox, pose};
							seed_shot_angles.reset();
							trigger_bt = bt_rec->simulation_time;
						}
						break;
					}
				}
			}
		}

		std::uint32_t chosen_aim_handle = desired_aim_handle;
		std::optional<float> chosen_aim_bt = desired_aim_bt;
		if ( priority_aim )
		{
			desired_aim = priority_aim;
			chosen_aim_handle = priority_aim_handle;
			chosen_aim_bt = priority_aim_bt;
		}

		// Target switch / kill delay and first-shot reaction delay
		if ( desired_aim && now_time > 0.f )
		{
			if ( state.active_aim_target != chosen_aim_handle )
			{
				if ( state.active_aim_target != 0 && config.kill_delay > 0.f )
				{
					state.target_switch_until = now_time + config.kill_delay;
				}
				state.active_aim_target = chosen_aim_handle;
				state.aim_target_since = now_time;
			}
			if ( now_time < state.target_switch_until || ( config.reaction_delay > 0.f && now_time - state.aim_target_since < config.reaction_delay ) )
			{
				desired_aim.reset();
			}
		}
		else if ( !desired_aim )
		{
			if ( state.active_aim_target != 0 && config.kill_delay > 0.f && now_time > 0.f )
			{
				state.target_switch_until = now_time + config.kill_delay;
			}
			state.active_aim_target = 0;
		}

		// Silent aim activation check (only when inside silent_fov)
		const bool use_silent = config.silent_aim && desired_aim &&
			angle_delta(*desired_aim, aim_reference).length_2d() <= config.silent_fov;
		const bool want_trigger_stop = trigger && config.trigger_autostop && (target.has_value() || any_nominal_trigger_target) &&
			local.velocity.length_2d() > weapon.weapon_max_speed * 0.34f;

		const auto apply_anti_preaim = [&]( legit_plan& plan ) {
			if ( !anti_preaim_active || has_visible_threat || desired_aim || manual_fire || plan.attack || !occluded_angle )
			{
				state.occluded_handle = 0;
				state.occluded_dwell_since = 0.f;
				return;
			}
			const auto delta = angle_delta(*occluded_angle, view);
			const float dist = delta.length_2d();
			if ( !std::isfinite(dist) || dist >= repel_fov )
			{
				state.occluded_handle = 0;
				state.occluded_dwell_since = 0.f;
				return;
			}
			// Do not fight active mouse sweeps; only gently drift off-center when dwelling on an occluded enemy.
			if ( view_move_deg > 0.35f )
			{
				state.occluded_dwell_since = now_time;
				return;
			}
			if ( state.occluded_handle != occluded_enemy_handle || state.occluded_dwell_since <= 0.f || now_time < state.occluded_dwell_since )
			{
				state.occluded_handle = occluded_enemy_handle;
				state.occluded_dwell_since = now_time;
				return;
			}
			if ( now_time - state.occluded_dwell_since < 0.12f )
				return;

			const float t = std::clamp(1.f - dist / repel_fov, 0.f, 1.f);
			const float smooth_t = t * t * (3.f - 2.f * t);
			const float yaw_sign = (delta.y >= 0.f) ? -1.f : 1.f;
			const float yaw_drift = std::clamp(smooth_t * 0.28f, 0.04f, 0.28f);
			plan.camera = sane_angle(math::vector3{ view.x, view.y + yaw_sign * yaw_drift, 0.f });
		};

		if ( target && !seed_mode && !nospread_mode && config.hitchance > 0.f )
		{
			const auto chance = inaccuracy && spread ? g_shared.calculate_hitchance(eye, bullet_angles,
				target->hitbox, target->pose, *inaccuracy, *spread) : std::nullopt;
			if ( !chance || *chance < config.hitchance ) target.reset();
		}
		const std::uint32_t pending = target ? target->handle : delay_target.value_or(0);
		if ( !pending )
		{
			state.pending_target = 0;
			auto plan = finish(false, desired_aim, use_silent);
			if ( chosen_aim_bt && ( manual_fire || use_silent ) ) plan.backtrack_sim_time = chosen_aim_bt;
			plan.want_stop = want_trigger_stop;
			apply_anti_preaim(plan);
			apply_nospread_if_needed(plan);
			return plan;
		}
		const float time = *local.current_time;
		if ( state.pending_target != pending || time < state.pending_since )
		{
			state.pending_target = pending;
			state.pending_since = time;
		}
		if ( revolver && !secondary && time - state.pending_since >= config.delay &&
			!(physical_buttons & (cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack)) &&
			g_shared.can_shoot(&command, controller.object) )
		{
			const std::uint32_t tick_offset = combat_offset({"CBasePlayerController", "m_nTickBase"});
			const std::uint32_t ready_offset = combat_offset({"C_CSWeaponBase", "m_nPostponeFireReadyTicks"});
			const std::uint32_t fraction_offset = combat_offset({"C_CSWeaponBase", "m_flPostponeFireReadyFrac"});
			const std::optional<int> tick = tick_offset ? memory::safe_read<int>(controller.object + tick_offset) : std::nullopt;
			const std::optional<int> ready = ready_offset ? memory::safe_read<int>(weapon.weapon + ready_offset) : std::nullopt;
			const std::optional<float> fraction = fraction_offset ? memory::safe_read<float>(weapon.weapon + fraction_offset) : std::nullopt;
			if ( !tick || !ready || !fraction || !std::isfinite(*fraction) ) return finish(false, desired_aim, use_silent);
			const bool release = *ready > 0 && ( *tick + 1 > *ready || ( *tick + 1 == *ready && *fraction <= 0.f ) );
			legit_plan result = finish(release && target.has_value(), desired_aim, use_silent);
			if ( result.attack && seed_shot_angles ) result.shot_angles = seed_shot_angles;
			if ( result.attack && trigger_bt ) result.backtrack_sim_time = trigger_bt;
			else if ( chosen_aim_bt && ( manual_fire || use_silent ) ) result.backtrack_sim_time = chosen_aim_bt;
			result.cock_revolver = !release;
			result.want_stop = want_trigger_stop;
			apply_anti_preaim(result);
			apply_nospread_if_needed(result);
			return result;
		}
		if ( !target )
		{
			auto plan = finish(false, desired_aim, use_silent);
			if ( chosen_aim_bt && ( manual_fire || use_silent ) ) plan.backtrack_sim_time = chosen_aim_bt;
			plan.want_stop = want_trigger_stop;
			apply_anti_preaim(plan);
			apply_nospread_if_needed(plan);
			return plan;
		}
		constexpr auto attacks = cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack;
		const bool attack = time - state.pending_since >= config.delay && !(physical_buttons & attacks) &&
			!(command.buttons.value & attacks) && g_shared.can_shoot(&command, controller.object);
		legit_plan result = finish(attack, desired_aim, use_silent);
		if ( result.attack && seed_shot_angles ) result.shot_angles = seed_shot_angles;
		if ( result.attack && trigger_bt ) result.backtrack_sim_time = trigger_bt;
		else if ( chosen_aim_bt && ( manual_fire || use_silent ) ) result.backtrack_sim_time = chosen_aim_bt;
		result.secondary = secondary;
		result.want_stop = want_trigger_stop;
		apply_anti_preaim(result);
		apply_nospread_if_needed(result);
		return result;
	}
}
