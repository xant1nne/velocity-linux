
// ================================================================================
// Telegram community:
// Bot: @imguisource_bot
// ImGui Source: @ImGui_Source_FIXNEY
// shit src 🧨: @il2cpp_src
// ================================================================================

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
			bool aim{}, recoil_control{}, standalone{}, trigger{}, head_only{}, seed{}, autowall{}, anti_preaim{};
			unsigned hitgroups{}, priority_hitgroup{};
			int fov_mode{};
			float fov{}, smooth{}, anti_preaim_delay{};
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

		legit_plan plan_aim( const math::vector3& view, const std::optional<math::vector3>& target, const std::optional<math::vector3>& punch, const weapon_options& config, bool attack, bool manual_fire )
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
			const auto distance = std::clamp( delta.length_2d( ) / 10.f, 0.f, 1.f );
			const auto factor = config.smooth > 0.f ? ( 1.f - .7f * distance * distance ) / config.smooth : 1.f;
			const auto corrected = sane_angle( view + delta * factor - ( recoil ? *punch : math::vector3{} ) );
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
			recoil_state recoil{};
			std::unordered_map<std::uint32_t, float> visible_since{};
		};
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
				out.recoil_control = out.aim && in.rcs.value;
				out.standalone = in.standalone_rcs.value;
				out.trigger = in.triggerbot.value;
				out.head_only = in.trigger_head_only.value;
				out.seed = in.give_me_your_seed.value;
				out.autowall = in.autowall.value;
				const int hitgroup_count = std::size(in.hitboxes.values);
				for ( int bit = 0; bit < hitgroup_count; ++bit )
					if ( in.hitboxes.values[bit] ) out.hitgroups |= 1u << bit;
				const int priority = in.priority_group.value;
				if ( priority > 0 && priority <= hitgroup_count )
					out.priority_hitgroup = 1u << (priority - 1);
				out.fov = out.aim ? std::clamp(in.fov.value, .5f, 30.f) : 0.f;
				out.fov_mode = std::clamp(in.fov_mode.value, 0, 1);
				out.anti_preaim = in.anti_preaim.value;
				out.anti_preaim_delay = std::clamp(in.anti_preaim_delay.value, 0, 300) / 1000.f;
				out.smooth = std::clamp(in.smooth.value, 0, 100);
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
		if ( state.owner != local.identity() || state.weapon != weapon.weapon ||
			 std::int64_t(command.number) - state.sequence != 1 )
			state = {};
		state.owner = local.identity();
		state.weapon = weapon.weapon;
		state.sequence = command.number;

		const auto& config = settings->weapons[weapon.weapon_type - first_weapon];
		if ( !config.aim && !config.recoil_control && !config.standalone && !config.trigger )
		{
			state = {};
			return {};
		}
		const bool menu_open = velocity::menu_open( );
		const bool manual_fire = !menu_open && ((physical_buttons | command.buttons.value) & cstypes::command_buttons::in_attack) != 0;
		const std::optional<math::vector3> native_punch = shot_view
			? native_shot_punch( pawn.object, shot_view->tick, shot_view->fraction ) : native_aim_punch( pawn.object );
		const math::vector3 punch = native_punch && finite( *native_punch ) ? *native_punch : math::vector3{};
		const bool control_recoil = manual_fire && (config.recoil_control || config.standalone) && native_punch && finite( *native_punch );
		const math::vector3 aim_reference = sane_angle( view + (control_recoil && state.recoil.tracking ? state.recoil.previous : math::vector3{}) );
		const auto finish = [&]( bool attack, const std::optional<math::vector3>& target = std::nullopt ) {
			const bool primary = control_recoil && config.recoil_control && config.aim && target.has_value( );
			const bool standalone = control_recoil && config.standalone && !primary;
			const math::vector3 previous = state.recoil.tracking ? state.recoil.previous : math::vector3{};
			const bool releasing = state.recoil.tracking && !manual_fire && settings->remove_recoil;
			const math::vector3 reference = sane_angle( view + (primary || standalone || releasing ? previous : math::vector3{}) );
			weapon_options aim_config = config;
			aim_config.recoil_control = primary;
			aim_config.standalone = false;
			legit_plan result = plan_aim( reference, target, primary ? std::optional{punch} : std::nullopt, aim_config, attack, manual_fire );
			if ( primary || standalone ) ( void )state.recoil.update( punch, manual_fire, true );
			else if ( !control_recoil ) state.recoil = {};
			if ( standalone )
			{
				result.camera = sane_angle( result.camera.value_or( reference ) - punch );
			}
			if ( releasing && !result.camera ) result.camera = reference;
			if ( (primary || standalone || releasing) && result.camera )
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

		const auto reload = config.aim ? memory::safe_read<std::uint8_t>( weapon.weapon + combat_offset( { "C_CSWeaponBase", "m_bInReload" } ) ) : std::nullopt;
		const auto clip = config.aim ? memory::safe_read<int>( weapon.weapon + combat_offset( { "C_BasePlayerWeapon", "m_iClip1" } ) ) : std::nullopt;
		const bool aim = config.aim && ( config.hitgroups || config.priority_hitgroup ) && reload && !*reload && clip && *clip > 0;
		const bool trigger = config.trigger && shot_view && finite(shot_view->angles) && native_punch && finite(*native_punch) &&
			local.current_time && std::isfinite(*local.current_time);
		if ( !aim && !trigger )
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
		const bool need_spread = trigger && (config.seed || config.hitchance > 0.f);
		const auto inaccuracy = no_spread ? std::optional{0.f} :
			(need_spread ? native_weapon_inaccuracy(weapon.weapon, false) : std::nullopt);
		const auto spread = no_spread ? std::optional{0.f} :
			(need_spread ? native_weapon_spread(weapon.weapon) : std::nullopt);

		const bool revolver = weapon.item_def_idx == 64;
		const bool secondary = revolver && no_spread;
		const math::vector3 nominal_forward = forward;
		bool test_trigger = trigger;
		if ( config.seed && trigger && !no_spread )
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
		float best_fov = config.fov;
		float best_priority_fov = config.fov;
		std::optional<trigger_hit> target;
		std::optional<std::uint32_t> delay_target;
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
			if ( aim )
			{
				bool any_visible_this_tick = false;
				const float now_t = local.current_time.value_or(0.f);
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
					(priority ? priority_aim : desired_aim) = angle;
				}
				if ( config.anti_preaim && !any_visible_this_tick )
				{
					state.visible_since.erase(enemy->handle);
				}
			}
			if ( trigger && ( ( config.seed && config.delay > 0.f ) || ( revolver && !secondary ) ) )
			{
				shared::penetration::result result;
				if ( g_shared.pen().run(eye, eye + nominal_forward * range, context, pawn.object, local.team, result) &&
					 permitted_hit(result, config) && (!config.head_only || result.hitgroup == 1) )
					delay_target = enemy->handle;
			}
			if ( test_trigger )
			{
				shared::penetration::result result;
				if ( !g_shared.pen().run(eye, eye + forward * range, context, pawn.object, local.team, result) ||
					 !permitted_hit(result, config) || (config.head_only && result.hitgroup != 1) ) continue;
				const auto hitbox = std::ranges::find(context.hitboxes, result.hitbox, &hitbox_entry::index);
				if ( hitbox == context.hitboxes.end() || hitbox->bone < 0 || hitbox->bone >= record.bone_count ) continue;
				const auto& pose = record.bones[hitbox->bone];
				const auto distance = (pose.position - eye).length_sqr();
				if ( !target || distance < target->distance )
					target = trigger_hit{enemy->handle, distance, *hitbox, pose};
			}
		}

		if ( priority_aim ) desired_aim = priority_aim;

		if ( target && !config.seed && config.hitchance > 0.f )
		{
			const auto chance = inaccuracy && spread ? g_shared.calculate_hitchance(eye, bullet_angles,
				target->hitbox, target->pose, *inaccuracy, *spread) : std::nullopt;
			if ( !chance || *chance < config.hitchance ) target.reset();
		}
		const std::uint32_t pending = target ? target->handle : delay_target.value_or(0);
		if ( !pending )
		{
			state.pending_target = 0;
			return finish(false, desired_aim);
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
			if ( !tick || !ready || !fraction || !std::isfinite(*fraction) ) return finish(false, desired_aim);
			const bool release = *ready > 0 && ( *tick + 1 > *ready || ( *tick + 1 == *ready && *fraction <= 0.f ) );
			legit_plan result = finish(release && target.has_value(), desired_aim);
			result.cock_revolver = !release;
			return result;
		}
		if ( !target ) return finish(false, desired_aim);
		constexpr auto attacks = cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack;
		const bool attack = time - state.pending_since >= config.delay && !(physical_buttons & attacks) &&
			!(command.buttons.value & attacks) && g_shared.can_shoot(&command, controller.object);
		legit_plan result = finish(attack, desired_aim);
		result.secondary = secondary;
		return result;
	}
}
