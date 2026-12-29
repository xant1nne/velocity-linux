#include <core/features/combat/movement_prediction.hpp>
#include <core/features/combat/aim_refinement.hpp>
#include <core/features/combat/multipoints.hpp>
#include <core/features/combat/antiaim_logic.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/shot_target.hpp>
#include <core/features/combat/pose_equivalence.hpp>
#include <core/features/combat/record_selection.hpp>
#include <core/features/combat/history_timing.hpp>
#include <core/features/combat/shot_history.hpp>
#include <core/features/combat/network_timing.hpp>
#include <core/systems/events.hpp>
#include <core/features/misc/shot_logs.hpp>
#include <core/features/esp/player/history_pose.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <core/systems/prediction.hpp>
#include <core/systems/hitboxes.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/settings.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/math/math.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/cstypes.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include <chrono>

namespace features::combat {
	using velocity::game::combat_offset;

	namespace {
		void rotate_movement( velocity::game::native_command* cmd, const math::vector3& old_angles, const math::vector3& new_angles )
		{
			if ( !cmd ) return;
			auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
			if ( !base ) return;

			const auto forward_move = base->forwardmove( );
			const auto side_move = base->leftmove( );

			math::vector3 old_forward{ }, old_right{ };
			math::helpers::angle_vectors_2d( old_angles.y, old_forward, old_right );

			math::vector3 new_forward{ }, new_right{ };
			math::helpers::angle_vectors_2d( new_angles.y, new_forward, new_right );

			const auto of = old_forward * forward_move;
			const auto os = old_right * side_move;

			const auto corrected_forward = new_forward.dot( of ) + new_forward.dot( os );
			const auto corrected_side = new_right.dot( of ) + new_right.dot( os );

			const auto pitch_sign = std::cos( new_angles.x * ( std::numbers::pi_v<float> / 180.0f ) ) < 0.0f ? -1.0f : 1.0f;
			base->set_forwardmove( std::clamp( corrected_forward * pitch_sign, -1.0f, 1.0f ) );
			base->set_leftmove( std::clamp( corrected_side, -1.0f, 1.0f ) );
		}
	} // namespace

	void rage::on_create_move( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage, std::optional<math::vector3> shot_pose )
	{
		m_shot_pose = shot_pose;
		m_unavailable_samples=0;
		// Settle shot diagnostics from the command path as well as the HUD render
		// path, so miss reasons remain available when the overlay is disabled.
		features::misc::g_shot_logs.tick( );
		m_debug_points.clear( );
		this->run_command( cmd, camera_view, allow_rage );
		static auto next_diagnostic=std::chrono::steady_clock::time_point{};
		const auto now=std::chrono::steady_clock::now();
		if (cmd && now>=next_diagnostic) {
			next_diagnostic=now+std::chrono::seconds(1);
			velocity::debug::log("[rage] command=%d weapon=%u decision=%s unavailable=%d",cmd->number,
				unsigned(g_shared.ctx().item_def_idx),shot_decision_name(m_decision),m_unavailable_samples);
		}
		// Debug drawing may drop a frame, but input must never wait for rendering.
		std::unique_lock lock( m_debug_mtx, std::try_to_lock );
		if ( lock.owns_lock( ) )
		{
			m_published_debug_points.swap( m_debug_points );
		}
	}

	void rage::confirm_fire( bool committed )
	{
		if ( !m_firing_this_tick ) return;
		if ( committed ) {
			g_shared.last_shoot_tick()=m_pending_shot_tick;
			g_shared.last_fire_time()=m_pending_shot_time;
			if ( !m_pending_melee ) m_fire_delay.fired();
			if ( m_pending_onshot ) {
				const auto& pose=*m_pending_onshot;
				features::esp::player::pending_onshot_pose.publish(pose.pawn,pose.handle,pose.command,
					std::span(pose.bones.data(),std::size_t(pose.count)),pose.count);
			}
			m_decision=shot_decision::committed;
		} else {
			m_firing_this_tick=false;
			m_zeus_fired=false;
			m_duckpeek_reduck=false;
			m_decision=shot_decision::rejected;
		}
		m_pending_onshot.reset();
	}

	void rage::run_command( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage )
	{
		m_decision=shot_decision::idle;
		m_pending_angles.reset();
		m_pending_onshot.reset();
		m_pending_attack=0;
		this->m_revolver_secondary = false;
		this->m_should_stop = false;
		this->m_firing_this_tick = false;
		this->m_release_duck_for_shot = false;
		if ( !velocity::game::combat_bindings_ready( ) ) { m_fire_delay.reset( ); return; }
		auto& ctx = g_shared.ctx( );
		const auto local_opt = velocity::game::latest_local_player( );
		if ( !local_opt )
		{
			m_fire_delay.reset( );
			return;
		}
		const auto& local = *local_opt;

		this->update_penetration_crosshair( local );

		if ( !ctx.valid )
		{
			this->m_revolver_cock_ticks = 0;
			return;
		}

		if ( !settings::g_combat.m_duckpeek.enabled.value )
		{
			this->m_release_duck_for_shot = false;
			this->m_duckpeek_reduck = false;
		}

		if ( this->m_zeus_fired )
		{
			this->m_zeus_fired = false;
			if ( settings::g_combat.m_zeusbot.drop_after.value && ctx.item_def_idx == 31 )
				( void )velocity::game::execute_server_command( "drop" );
			return;
		}

		const auto is_knife = ( ctx.weapon_type == cstypes::weapon_type::knife );
		const auto is_taser = ( ctx.weapon_type == cstypes::weapon_type::taser );
		if ( !allow_rage && !is_knife && !is_taser )
		{
			this->m_revolver_cock_ticks = 0;
			this->m_duckpeek_reduck = false;
			m_fire_delay.reset();
			return;
		}
		if ( !settings::g_combat.m_ragebot.enabled.value ) m_fire_delay.reset( );

		if ( !is_knife && !is_taser && ( ctx.weapon_type < cstypes::weapon_type::pistol || ctx.weapon_type > cstypes::weapon_type::lmg ) )
		{
			return;
		}

		const auto entities = velocity::game::runtime_entities( );
		const auto ctrl_rec = entities ? entities->by_handle( local.controller_handle ) : std::nullopt;
		const auto local_controller = ctrl_rec ? ctrl_rec->object : 0;

		auto aim_ctx = this->build_context( cmd, local );
		if ( std::isfinite( camera_view.x ) && std::isfinite( camera_view.y ) ) aim_ctx.view_angles = camera_view;
		// Input history can contain the anti-aim or previous silent-shot pose.
		// Melee FOV follows the rendered camera the player is actually looking through.
		if ( is_knife && velocity::game::visual_camera.valid && std::isfinite( velocity::game::visual_camera.angles.x ) && std::isfinite( velocity::game::visual_camera.angles.y ) )
			aim_ctx.view_angles = velocity::game::visual_camera.angles;

		if ( is_knife )
		{
			if ( !g_shared.can_shoot( cmd, local_controller ) )
			{
				return;
			}
			this->run_knife( cmd, aim_ctx, local );
		}
		else if ( is_taser )
		{
			if ( !g_shared.can_shoot( cmd, local_controller ) )
			{
				return;
			}
			this->run_taser( cmd, aim_ctx, local );
		}
		else if ( ctx.item_def_idx == 64 ) // weapon_r8_revolver
		{
			this->auto_revolver( cmd, aim_ctx, local );
		}
		else
		{
			this->m_revolver_cock_ticks = 0;
			if ( !g_shared.can_shoot( cmd, local_controller ) )
			{
				if ( settings::g_combat.m_ragebot.fire_delay_ms.value > 0 && std::chrono::steady_clock::now( ) >= m_next_delay_scan )
				{
					m_next_delay_scan = std::chrono::steady_clock::now( ) + std::chrono::milliseconds( 100 );
					this->run_gun( cmd, aim_ctx, local, false );
				}
				return;
			}
			this->run_gun( cmd, aim_ctx, local );
		}
	}

	rage::aim_context rage::build_context( velocity::game::native_command* cmd, const velocity::game::local_player& local ) const
	{
		auto& ctx = g_shared.ctx( );
		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;

		aim_context out{ };
		out.velocity = local.velocity;
		if ( local_pawn ) out.velocity=memory::safe_read<math::vector3>(local_pawn+combat_offset({"C_BaseEntity","m_vecAbsVelocity"})).value_or(math::vector3{INFINITY,INFINITY,INFINITY});
		out.spread = g_shared.get_spread( );
		out.predicted_inaccuracy = g_shared.get_inaccuracy( true );

		if ( local_pawn )
		{
			const auto height = memory::safe_read<float>( local_pawn + combat_offset( { "C_BaseModelEntity", "m_vecViewOffset" } ) + combat_offset( { "CNetworkViewOffsetVector", "m_vecZ" } ) ).value_or( 64.f );
			out.standing_eye_delta = std::clamp( 64.f - height, 0.f, 36.f );
		}

		g_shared.sh( ).snapshot( local_pawn, ctx.weapon_services, cmd );

		ctx.spread = out.spread;
		ctx.inaccuracy = out.predicted_inaccuracy;

		if ( cmd )
		{
			const auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
			if ( base && base->has_viewangles( ) )
			{
				const auto* va = base->viewangles( );
				out.view_angles = { va->x( ), va->y( ), va->z( ) };
			}
			else
			{
				out.view_angles = velocity::game::visual_camera.angles;
			}
		}
		else
		{
			out.view_angles = velocity::game::visual_camera.angles;
		}

		const auto flags = local_pawn ? memory::safe_read<std::uint32_t>( local_pawn + combat_offset( { "C_BaseEntity", "m_fFlags" } ) ).value_or( 0 ) : 1;
		out.on_ground = ( flags & 1 ) != 0;
		out.is_scoped = ctx.is_scoped;
		out.weapon_max_speed = ctx.weapon_max_speed;
		out.accurate_threshold = ctx.weapon_max_speed * 0.34f;

		return out;
	}

	std::optional<rage::stop_prediction> rage::predict_stop( const aim_context& ctx, const math::vector3& current_eye, const velocity::game::local_player& local ) const
	{
		const auto& shared_ctx = g_shared.ctx( );
		const auto speed = ctx.velocity.length_2d( );
		if ( !ctx.on_ground )
		{
			const auto& cfg_group = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );
			if ( !cfg_group.autostop_air.value || speed <= 0.9f )
			{
				return std::nullopt;
			}
			const auto cv=velocity::game::latest_convars();
			const auto entities=velocity::game::runtime_entities();
			const auto pawn=entities ? entities->by_handle(local.pawn_handle) : std::nullopt;
			const auto movement=pawn ? memory::safe_read<std::uintptr_t>(pawn->object+combat_offset({"C_BasePlayerPawn","m_pMovementServices"})) : std::nullopt;
			const auto pre=pawn && movement ? systems::prediction::capture_prestate(pawn->object,*movement) : std::nullopt;
			const auto hulls=systems::prediction::movement_hulls();
			if ( !pawn || !pre || !hulls || !cv.gravity || !cv.air_acceleration || !cv.standable_normal ||
				!std::isfinite(*cv.gravity) || *cv.gravity<0.f || !std::isfinite(*cv.standable_normal) ||
				*cv.standable_normal<=0.f || *cv.standable_normal>1.f ) return {};
			auto velocity=pre->networked_velocity;
			auto origin=pre->origin;
			static thread_local std::optional<std::uint32_t> duck_off;
			if ( !duck_off ) duck_off = systems::schemas::try_lookup("CCSPlayer_MovementServices", fnv1a::runtime_hash("m_flDuckAmount"));
			const float duck_amt = (duck_off && movement) ? memory::safe_read<float>(*movement + *duck_off).value_or(0.f) : 0.f;
			const bool is_ducking = (pre->flags & 2u) != 0 || duck_amt > 0.f;
			float sim_stamina = pre->stamina;
			const float recovery = cv.stamina_recovery.value_or(60.f);
			const auto hull=(pre->flags & 2u) ? hulls->ducked : hulls->standing;
			for ( int tick=0; tick<10; ++tick ) {
				if ( sim_stamina > 0.f ) sim_stamina = std::max(0.f, sim_stamina - recovery * cstypes::tick_interval);
				const float eff_max = effective_move_speed(shared_ctx.weapon_max_speed, sim_stamina, duck_amt, is_ducking);
				const float horizontal=velocity.length_2d();
				const auto brake=predict_air_brake(horizontal,eff_max,*cv.air_acceleration,
					pre->surface_friction,cstypes::tick_interval);
				if ( !brake || brake->input<=0.f ) return {};
				if ( horizontal>0.f ) { velocity.x*=brake->speed/horizontal; velocity.y*=brake->speed/horizontal; }
				velocity.z-=*cv.gravity*cstypes::tick_interval*.5f;
				const auto trace=velocity::game::trace_player_bbox(origin,origin+velocity*cstypes::tick_interval,
					hull.mins,hull.maxs,pawn->object);
				if ( !trace || trace->all_solid ) return {};
				origin=trace->end;
				if ( trace->fraction<1.f ) {
					// A landing changes flags/duck/accuracy; this estimator cannot substitute a native landing simulation.
					if ( trace->normal.z>=*cv.standable_normal ) return {};
					velocity-=trace->normal*std::min(0.f,velocity.dot(trace->normal));
				}
				velocity.z-=*cv.gravity*cstypes::tick_interval*.5f;
				if ( brake->speed<=1.f || tick==9 ) {
					const auto inaccuracy=g_shared.get_inaccuracy_at_velocity(pawn->object,velocity);
					if ( !std::isfinite(inaccuracy) || inaccuracy<0.f ) return {};
					return stop_prediction{current_eye+(origin-pre->origin),inaccuracy};
				}
			}
			return {};
		}

		const auto entities=velocity::game::runtime_entities();
		const auto pawn=entities ? entities->by_handle(local.pawn_handle) : std::nullopt;
		const auto movement=pawn ? memory::safe_read<std::uintptr_t>(pawn->object+combat_offset({"C_BasePlayerPawn","m_pMovementServices"})) : std::nullopt;
		const auto pre=pawn && movement ? systems::prediction::capture_prestate(pawn->object,*movement) : std::nullopt;
		const auto hulls=systems::prediction::movement_hulls();
		const auto cv=velocity::game::latest_convars();
		if (!pawn || !pre || !hulls || !cv.friction || !cv.stop_speed || !cv.acceleration) return {};
		const auto& config=settings::g_combat.m_ragebot.get_group(shared_ctx.weapon_type);
		const bool slide=config.autostop_slide.value && !(shared_ctx.weapon_type == cstypes::weapon_type::sniper && ctx.is_scoped);
		const float target=slide ? ctx.weapon_max_speed*(0.34f*0.99f) : 0.f;
		if (speed <= target+1.f) return {};
		static thread_local std::optional<std::uint32_t> ground_duck_off;
		if ( !ground_duck_off ) ground_duck_off = systems::schemas::try_lookup("CCSPlayer_MovementServices", fnv1a::runtime_hash("m_flDuckAmount"));
		const float duck_amt = (ground_duck_off && movement) ? memory::safe_read<float>(*movement + *ground_duck_off).value_or(0.f) : 0.f;
		const bool is_ducking = (pre->flags & 2u) != 0 || duck_amt > 0.f;
		float sim_stamina = pre->stamina;
		const float recovery = cv.stamina_recovery.value_or(60.f);
		auto velocity=pre->networked_velocity; velocity.z=0.f;
		auto origin=pre->origin;
		const auto hull=(pre->flags & 2u) ? hulls->ducked : hulls->standing;
		for (int tick=0; tick<15; ++tick) {
			if ( sim_stamina > 0.f ) sim_stamina = std::max(0.f, sim_stamina - recovery * cstypes::tick_interval);
			const float eff_max = effective_move_speed(ctx.weapon_max_speed, sim_stamina, duck_amt, is_ducking);
			const float current_speed=velocity.length_2d();
			const auto brake=predict_brake(current_speed,target,eff_max,*cv.friction,
				*cv.stop_speed,*cv.acceleration,pre->surface_friction,cstypes::tick_interval);
			if (!brake) return {};
			velocity=current_speed > 0.f ? velocity*(brake->speed/current_speed) : math::vector3{};
			const auto trace=velocity::game::trace_player_bbox(origin,origin+velocity*cstypes::tick_interval,hull.mins,hull.maxs,pawn->object);
			if (!trace || trace->all_solid) return {};
			origin=trace->end;
			if (trace->fraction < 1.f) velocity-=trace->normal*std::min(0.f,velocity.dot(trace->normal));
			if (velocity.length_2d() <= target+1.f) {
				const auto inaccuracy=g_shared.get_inaccuracy_at_velocity(pawn->object,velocity);
				if (!std::isfinite(inaccuracy) || inaccuracy<0.f) return {};
				return stop_prediction{current_eye+(origin-pre->origin),inaccuracy};
			}
		}
		return {};
	}

	std::vector<rage::candidate> rage::gather_candidates( const velocity::game::local_player& local, float max_distance_sq ) const
	{
		const auto& shared_ctx = g_shared.ctx( );
		const auto entities = velocity::game::runtime_entities( );
		if ( !entities || !entities->valid( ) )
		{
			return { };
		}

		const auto bindings = velocity::game::current_player_bindings( );
		if ( !bindings )
		{
			return { };
		}

		std::vector<candidate> out;
		out.reserve( 64 );

		const_cast<rage*>( this )->m_extrapolated_records.clear( );
		const_cast<rage*>( this )->m_extrapolated_records.reserve( 64 );

		for ( int index = 1; index <= 64; ++index )
		{
			const auto controller = entities->by_index( index );
			if ( !controller ) continue;
			const auto& r = *controller;
			if ( !r.object || r.handle == local.controller_handle )
			{
				continue;
			}

			auto frame = velocity::game::read_player_frame( *entities, r, *bindings, velocity::game::player_frame_detail::combat );
			if ( !frame || !local.other_team( frame->team ) || frame->health <= 0 )
			{
				continue;
			}

			const auto pawn_rec = entities->by_handle( frame->pawn );
			if ( !pawn_rec || !pawn_rec->object )
			{
				continue;
			}

			const auto pawn = pawn_rec->object;
			const auto immunity = memory::safe_read<bool>( pawn + combat_offset( { "C_CSPlayerPawn", "m_bGunGameImmunity" } ) ).value_or( false );
			if ( immunity )
			{
				continue;
			}

			auto records = g_shared.lc( ).get_valid_records( pawn );
			if ( !settings::g_combat.m_ragebot.backtrack.value && records.size( ) > 1 )
			{
				records.resize( 1 );
			}

			auto extrap = shared_ctx.weapon_type >= cstypes::weapon_type::pistol && shared_ctx.weapon_type <= cstypes::weapon_type::lmg
				? g_shared.lc().extrapolate(pawn) : std::nullopt;
			if ( extrap.has_value( ) )
			{
				const_cast<rage*>( this )->m_extrapolated_records.push_back( std::move( *extrap ) );
				records.insert( records.begin( ), &const_cast<rage*>( this )->m_extrapolated_records.back( ) );
			}

			if ( records.empty( ) )
			{
				continue;
			}

			if ( max_distance_sq > 0.0f )
			{
				const auto origin = g_shared.get_shoot_position( );
				auto closest_sq = ( records.front( )->origin - origin ).length_sqr( );
				for ( const auto* record : records )
					closest_sq = std::min( closest_sq, ( record->origin - origin ).length_sqr( ) );

				if ( closest_sq > max_distance_sq )
				{
					continue;
				}
			}

			candidate c{ };
			c.pawn = pawn;
			c.health = frame->health;
			c.armor = frame->armor;

			std::array<int, k_max_scan_records> record_indices{ };
			const auto picked_count = select_record_indices( int(records.size()), records.front()->extrapolated, record_indices );

			for ( auto i = 0; i < picked_count; ++i )
			{
				c.records[ i ] = records[ static_cast<std::size_t>( record_indices[ i ] ) ];
			}
			c.record_count = picked_count;

			if ( shared_ctx.weapon_type >= cstypes::weapon_type::pistol && shared_ctx.weapon_type <= cstypes::weapon_type::lmg )
			{
				const auto& config = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );
				c.min_damage = this->get_min_damage( config, c.health, config.min_damage_override.value );
			}

			out.push_back( std::move( c ) );
		}


		return out;
	}

	void rage::publish_force_shot_binds( )
	{
		const auto& groups = settings::g_combat.m_ragebot.groups;
		std::uint32_t mask{};
		for ( std::size_t i = 0; i < groups.size( ); ++i )
			mask |= std::uint32_t( groups[ i ].force_shot.value ) << i;

		m_force_shot_binds.store( mask, std::memory_order_relaxed );
	}

	bool rage::scan_time_remaining( bool geometry ) const
	{
		const auto deadline = geometry ? m_geometry_deadline : m_scan_deadline;
		if ( deadline == std::chrono::steady_clock::time_point{} || std::chrono::steady_clock::now() < deadline ) return true;
		m_scan_deferred = true;
		return false;
	}

	void rage::run_gun( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local, bool allow_fire )
	{
		if ( !settings::g_combat.m_ragebot.enabled.value ) { m_fire_delay.reset(); return; }
		using clock = std::chrono::steady_clock;
		const auto started = clock::now();
		// Keep native traces on the engine thread. With 1 eye and <= 3 records per
		// target plus cached spread patterns, normal scans finish well under 1 ms.
		m_scan_deadline = started + std::chrono::microseconds(5000);
		m_geometry_deadline = started + std::chrono::microseconds(3000);
		m_scan_offset = m_scan_deferred ? m_scan_offset + 1 : 0;
		m_scan_deferred = false;
		struct scan_timer {
			rage& owner;
			clock::time_point started;
			int command;
			~scan_timer() {
				owner.m_scan_line_batch = nullptr;
				owner.m_scan_native_trace.reset();
				owner.m_scan_deadline = {};
				owner.m_geometry_deadline = {};
				if ( owner.m_scan_deferred && !owner.m_firing_this_tick )
					owner.m_decision = shot_decision::deferred;
				const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(clock::now() - started);
				if ( elapsed < std::chrono::milliseconds(4) ) return;
				static thread_local auto next_report = clock::time_point{};
				const auto now = clock::now();
				if ( now < next_report ) return;
				next_report = now + std::chrono::seconds(1);
				velocity::debug::log("[rage] scan_perf command=%d elapsed_us=%lld deferred=%d", command,
					static_cast<long long>(elapsed.count()), int(owner.m_scan_deferred));
			}
		} timer{*this, started, cmd ? cmd->number : -1};
		const auto weapon = g_shared.ctx();
		const auto& config = settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const float required = std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value, 0, 100) / 100.f;
		auto candidates = gather_candidates(local);
		if ( candidates.empty() ) { m_fire_delay.reset(); m_decision=m_unavailable_samples ? shot_decision::unavailable : shot_decision::no_target; return; }
		std::rotate(candidates.begin(), candidates.begin() + m_scan_offset % candidates.size(), candidates.end());
		m_scan_native_trace = velocity::game::prepare_native_bullet_context();
		const auto backend = m_scan_native_trace ? std::optional{m_scan_native_trace->backend} : velocity::game::acquire_trace_backend();
		const auto entities = velocity::game::runtime_entities();
		const auto shooter = entities ? entities->by_handle(local.pawn_handle) : std::nullopt;
		if ( !shooter ) return;
		m_scan_shooter = shooter->object;
		m_scan_team = local.team;
		m_scan_weapon_mode = memory::safe_read<int>(weapon.weapon+combat_offset({"C_CSWeaponBase","m_weaponMode"}));
		if ( !m_scan_weapon_mode || *m_scan_weapon_mode < 0 || *m_scan_weapon_mode > 1 ) return;
		m_scan_engine_no_spread = velocity::game::latest_convars().weapon_accuracy_nospread.value_or(false);
		velocity::game::trace_line_batch batch;
		if ( backend && velocity::game::prepare_trace_line_batch(batch,*backend,m_scan_shooter,0x1c3003,4) )
			m_scan_line_batch = &batch;
		auto eyes = g_shared.sh().get_candidates();
		if ( eyes.count == 0 ) { eyes.entries[0].position=g_shared.get_shoot_position(); eyes.count=1; }
		else if ( eyes.count > 1 ) { eyes.count = 1; }
		const auto scan = [&](const math::vector3& offset, float inaccuracy) {
			std::vector<scan_hit> hits;
			const auto rank_deadline = m_geometry_deadline;
			m_geometry_deadline = std::min(rank_deadline, clock::now() + std::chrono::microseconds(1500));
			for ( int i=0; i<eyes.count; ++i ) {
				const auto eye = eyes.entries[i].position + offset;
				if ( !finite_vector(eye) ) continue;
				auto found = scan_players(eye, inaccuracy, ctx, candidates);
				const auto first = hits.size();
				for ( auto& hit : found ) {
					hit.source_eye.position = eye;
					hit.geometry_index += first;
					hits.push_back(std::move(hit));
				}
			}
			m_geometry_deadline = rank_deadline;
			return hits;
		};
		const auto& groups = settings::g_combat.m_ragebot.groups;
		const auto group_index = &config - groups.data();
		const bool bound = (m_force_shot_binds.load(std::memory_order_relaxed) & (std::uint32_t{1} << group_index)) != 0;
		const bool force_enabled = ctx.on_ground ? bound : config.force_shot_air.value || (bound && ctx.velocity.length_2d() <= .1f);
		const bool force = force_enabled && g_shared.is_max_accuracy(ctx.predicted_inaccuracy);
		auto hits = scan({}, ctx.predicted_inaccuracy);
		const bool want_scope = allow_fire && cmd && settings::g_combat.m_autos.scope.value &&
			weapon.weapon_type == cstypes::weapon_type::sniper && !weapon.is_scoped;
		const auto request_scope = [&] {
			const auto now=std::chrono::steady_clock::now();
			if ( m_scope_weapon != weapon.weapon ) { m_scope_weapon=weapon.weapon; m_next_scope={}; }
			if ( now >= m_next_scope && !(cmd->buttons.value & cstypes::command_buttons::in_second_attack) ) {
				cmd->buttons.value |= cstypes::command_buttons::in_second_attack;
				cmd->buttons.changed |= cstypes::command_buttons::in_second_attack;
				cmd->buttons.scroll &= ~cstypes::command_buttons::in_second_attack;
				const int history_size=cmd->message.input_history_size();
				if ( history_size > 0 ) cmd->message.set_attack2_start_history_index(history_size-1);
				m_next_scope=now+std::chrono::duration_cast<std::chrono::steady_clock::duration>(
					std::chrono::duration<float>(8.f*cstypes::tick_interval));
			}
			m_decision=shot_decision::scoping;
		};
		if ( want_scope )
		{
			for ( auto& hit : hits )
			{
				if ( !scan_time_remaining() ) break;
				if ( trace_scan_point(hit) ) {
					request_scope();
					if ( config.autostop.value && should_stop_movement(ctx) ) m_should_stop = true;
					return;
				}
			}
			m_decision = shot_decision::no_target;
			return;
		}
		auto ranked = rank_targets(ctx,hits,ctx.predicted_inaccuracy);
		const bool duckpeek=settings::g_combat.m_duckpeek.enabled.value && ctx.on_ground;
		bool point_refined=false;
		while ( !ranked.empty() && scan_time_remaining() ) {
			auto best=refine_best(ranked,ctx.predicted_inaccuracy,ctx.spread,force);
			if ( duckpeek && m_duckpeek_reduck ) break;
			if (!best.valid && !point_refined && !m_scan_deferred && !ranked.empty() && allow_fire && cmd && config.dynamic_pointscale.value &&
				config.pointscale>0.f && !config.nospread_enabled()) {
				point_refined=true;
				const auto& original = ranked.front();
				const auto adjusted=refine_aim_point(original,ctx,ctx.predicted_inaccuracy,ctx.spread);
				if (adjusted.valid && !(adjusted.hit.position == original.hit.position) &&
					(adjusted.rank.passes || force) &&
					fire_gun(cmd,adjusted,force,adjusted.hit.source_eye.position,local,allow_fire)) {
					if (duckpeek && m_firing_this_tick) { m_duckpeek_reduck=true; m_release_duck_for_shot=false; }
					return;
				}
			}
			if ( !best.valid ) break;
			m_revolver_target_viable=true;
			if ( fire_gun(cmd,best,force,best.hit.source_eye.position,local,allow_fire) ) {
				if ( duckpeek && m_firing_this_tick ) { m_duckpeek_reduck=true; m_release_duck_for_shot=false; }
				return;
			}
			// Reject only this plan. Other records/points may still be shootable.
			ranked.erase(ranked.begin());
		}
		if ( duckpeek && !m_duckpeek_reduck && ctx.standing_eye_delta > 1.f && scan_time_remaining() ) {
			// Plaguecheat 0x2a6ff9 + 0x335d30: gate new uncrouch on recovered duck_speed
			// (avoids crouch-fatigue slowdown) and verify standing hull ceiling clearance.
			bool can_peek = true;
			const auto movement = memory::safe_read<std::uintptr_t>(m_scan_shooter + combat_offset({"C_BasePlayerPawn", "m_pMovementServices"}));
			static thread_local std::optional<std::uint32_t> speed_off;
			if ( !speed_off ) speed_off = systems::schemas::try_lookup("CCSPlayer_MovementServices", fnv1a::runtime_hash("m_flDuckSpeed"));
			if ( movement && speed_off ) {
				const auto duck_speed = memory::safe_read<float>(*movement + *speed_off);
				if ( duck_speed && std::isfinite(*duck_speed) && *duck_speed < 7.5f ) can_peek = false;
			}
			if ( can_peek && movement ) {
				const auto pre = systems::prediction::capture_prestate(m_scan_shooter, *movement);
				const auto hulls = systems::prediction::movement_hulls();
				if ( pre && hulls ) {
					const auto ceil_trace = velocity::game::trace_player_bbox(
						pre->origin, pre->origin, hulls->standing.mins, hulls->standing.maxs, m_scan_shooter);
					if ( !ceil_trace || ceil_trace->all_solid || ceil_trace->fraction < 1.f ) can_peek = false;
				}
			}
			if ( can_peek ) {
				const float inaccuracy=get_standing_inaccuracy(local,ctx);
				for ( const float frac : { 0.55f, 1.f } ) {
					if ( !scan_time_remaining() ) break;
					auto rising=rank_targets(ctx,scan({0.f,0.f,ctx.standing_eye_delta * frac},inaccuracy),inaccuracy);
					const auto planned=refine_best(rising,inaccuracy,ctx.spread,false,true);
					if ( planned.valid && planned.hitchance >= required ) {
						m_release_duck_for_shot=true;
						if ( config.autostop.value && should_stop_movement(ctx) ) m_should_stop=true;
						break;
					}
				}
			}
		}
		if ( ranked.empty() ) {
			if ( !m_scan_deferred ) m_fire_delay.reset();
			m_decision=m_unavailable_samples ? shot_decision::unavailable : shot_decision::no_target;
			return;
		}
		m_decision=m_unavailable_samples ? shot_decision::unavailable : shot_decision::inaccurate;
		if ( config.autostop.value && should_stop_movement(ctx) ) {
			bool stop_viable = false;
			const std::size_t probe_limit = std::min<std::size_t>(ranked.size(), 4);
			for ( std::size_t i = 0; i < probe_limit; ++i ) {
				auto probe_hit = ranked[i].hit;
				if ( trace_scan_point(probe_hit) ) { stop_viable = true; break; }
			}
			if ( !stop_viable && config.autostop_early.value && scan_time_remaining() ) {
				if ( const auto stop = predict_stop(ctx, eyes.entries[0].position, local) ) {
					const auto offset = stop->eye - eyes.entries[0].position;
					const std::size_t early_limit = std::min<std::size_t>(ranked.size(), 2);
					for ( std::size_t i = 0; i < early_limit; ++i ) {
						auto probe_hit = ranked[i].hit;
						probe_hit.source_eye.position = probe_hit.source_eye.position + offset;
						if ( trace_scan_point(probe_hit) ) { stop_viable = true; break; }
					}
				}
			}
			m_should_stop = stop_viable;
			if ( m_should_stop ) m_decision = shot_decision::stopping;
		}
		if ( !m_scan_deferred ) m_fire_delay.reset();
	}

	void rage::run_taser( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local )
	{
		if ( !settings::g_combat.m_zeusbot.enabled.value )
		{
			return;
		}

		auto candidates = this->gather_candidates( local );
		if ( candidates.empty( ) )
		{
			return;
		}

		auto eye_candidates = g_shared.sh( ).get_candidates( );
		if ( eye_candidates.count == 0 )
		{
			eye_candidates.entries[ 0 ].position = g_shared.get_shoot_position( );
			eye_candidates.count = 1;
		}

		std::vector<scan_hit> all_hits;

		for ( auto i = 0; i < eye_candidates.count; ++i )
		{
			const auto& candidate_eye = eye_candidates.entries[ i ].position;
			if ( !std::isfinite( candidate_eye.x ) || !std::isfinite( candidate_eye.y ) || !std::isfinite( candidate_eye.z ) || candidate_eye.length_sqr( ) < .01f ) continue;
			auto hits = this->scan_taser( eye_candidates.entries[ i ].position, ctx, candidates, local );
			for ( auto& h : hits )
			{
				h.source_eye = eye_candidates.entries[ i ];
				all_hits.push_back( std::move( h ) );
			}
		}

		if ( all_hits.empty( ) )
		{
			return;
		}

		target best{ };
		for ( const auto& h : all_hits )
		{
			if ( !best.valid || h.score > best.score )
			{
				best.hit = h;
				best.hitchance = 1.0f;
				best.score = h.score;
				best.valid = true;
			}
		}

		if ( best.valid )
		{
			this->fire_melee( cmd, best, local );
			this->m_zeus_fired = this->m_firing_this_tick;
		}
	}

	void rage::run_knife( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local )
	{
		if ( !settings::g_combat.m_knifebot.enabled.value )
		{
			return;
		}

		const auto info = this->get_knife_info( local );
		if ( !info.can_slash && !info.can_stab )
		{
			return;
		}

		constexpr auto max_knife_dist_sq = 150.0f * 150.0f;
		auto candidates = this->gather_candidates( local, max_knife_dist_sq );
		if ( candidates.empty( ) )
		{
			return;
		}

		auto eye_candidates = g_shared.sh( ).get_candidates( );
		if ( eye_candidates.count == 0 )
		{
			eye_candidates.entries[ 0 ].position = g_shared.get_shoot_position( );
			eye_candidates.count = 1;
		}

		std::vector<scan_hit> all_hits;

		for ( auto i = 0; i < eye_candidates.count; ++i )
		{
			const auto& candidate_eye = eye_candidates.entries[ i ].position;
			if ( !std::isfinite( candidate_eye.x ) || !std::isfinite( candidate_eye.y ) || !std::isfinite( candidate_eye.z ) || candidate_eye.length_sqr( ) < .01f ) continue;
			auto hits = this->scan_knife( eye_candidates.entries[ i ].position, ctx, info, candidates, local );
			for ( auto& h : hits )
			{
				h.source_eye = eye_candidates.entries[ i ];
				all_hits.push_back( std::move( h ) );
			}
		}

		if ( all_hits.empty( ) )
		{
			return;
		}

		target best{ };
		target best_backstab{ };

		for ( const auto& h : all_hits )
		{
			auto& dest = h.is_backstab ? best_backstab : best;
			if ( !dest.valid || h.score > dest.score )
			{
				dest.hit = h;
				dest.hitchance = 1.0f;
				dest.score = h.score;
				dest.valid = true;
			}
		}

		auto& chosen = best_backstab.valid ? best_backstab : best;
		if ( !chosen.valid )
		{
			return;
		}

		this->m_knife_attack = static_cast<std::uint8_t>( chosen.hit.attack_type );
		this->fire_melee( cmd, chosen, local );
	}

	void rage::auto_revolver( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local )
	{
		this->m_revolver_target_viable = false;
		this->m_revolver_shot_viable = false;
		this->m_revolver_secondary = false;

		const auto entities = velocity::game::runtime_entities( );
		const auto ctrl_rec = entities ? entities->by_handle( local.controller_handle ) : std::nullopt;
		const auto local_controller = ctrl_rec ? ctrl_rec->object : 0;

		const auto automatic = settings::g_combat.m_autos.revolver.value;
		const auto eligible = g_shared.can_shoot( cmd, local_controller, false );


		const auto cancel_cock = [ & ] {
			if ( cmd && this->m_revolver_cock_ticks )
			{
				cmd->buttons.value &= ~cstypes::command_buttons::in_attack;
				cmd->buttons.changed |= cstypes::command_buttons::in_attack;
				cmd->buttons.scroll &= ~cstypes::command_buttons::in_attack;
				cmd->message.set_attack1_start_history_index( -1 );
			}
			this->m_revolver_cock_ticks = 0;
		};

		if ( !settings::g_combat.m_ragebot.enabled.value || !eligible || !automatic )
		{
			cancel_cock( );
			return;
		}

		this->m_revolver_secondary = settings::g_combat.m_autos.revolver_mode.value == 1;

		if ( this->m_revolver_secondary )
		{
			cancel_cock( );
			const auto mode_address = g_shared.ctx( ).weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } );
			const auto old_mode = memory::safe_read<int>( mode_address );
			if (!old_mode || (*old_mode != 0 && *old_mode != 1)) { cancel_cock(); return; }
			auto& shared = g_shared.ctx( );
			const auto old_inaccuracy = shared.inaccuracy;
			const auto old_spread = shared.spread;
			if (!memory::safe_write<int>(mode_address,1)) { cancel_cock(); return; }
			struct restore_secondary { std::uintptr_t address; int mode; ~restore_secondary() { (void)memory::safe_write<int>(address,mode); } } restore_mode{mode_address,*old_mode};

			auto secondary_ctx = ctx;
			secondary_ctx.spread = g_shared.get_spread( );
			secondary_ctx.predicted_inaccuracy = g_shared.get_inaccuracy( false );
			shared.spread = secondary_ctx.spread;
			shared.inaccuracy = secondary_ctx.predicted_inaccuracy;

			const auto tick = local_controller
				? memory::safe_read<int>( local_controller + combat_offset( { "CBasePlayerController", "m_nTickBase" } ) ).value_or( 0 )
				: 0;
			const auto next = memory::safe_read<int>( shared.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextSecondaryAttackTick" } ) ).value_or( 0 );
			if ( tick >= next && tick >= g_shared.last_shoot_tick( ) + 2 )
			{
				this->run_gun( cmd, secondary_ctx, local );
			}

			shared.inaccuracy = old_inaccuracy;
			shared.spread = old_spread;
			this->m_revolver_secondary = false;
			return;
		}

		if ( !cmd )
		{
			cancel_cock( );
			return;
		}

		const auto mode_address = g_shared.ctx( ).weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } );
		const auto old_mode = memory::safe_read<int>( mode_address );
		if (!old_mode || (*old_mode != 0 && *old_mode != 1)) { cancel_cock(); return; }
		struct mode_restore { std::uintptr_t address; int value; ~mode_restore( ) { ( void )memory::safe_write<int>( address, value ); } } restore_mode{ mode_address, *old_mode };
		if (!memory::safe_write<int>(mode_address,0)) { cancel_cock(); return; }

		auto primary_ctx = ctx;
		primary_ctx.spread = g_shared.get_spread( );
		primary_ctx.predicted_inaccuracy = g_shared.get_inaccuracy( false );
		this->run_gun( cmd, primary_ctx, local, false );

		const auto base_tick=local_controller ? memory::safe_read<int>(local_controller+combat_offset({"CBasePlayerController","m_nTickBase"})) : std::nullopt;
		const auto ready_ticks=memory::safe_read<int>(g_shared.ctx().weapon+combat_offset({"C_CSWeaponBase","m_nPostponeFireReadyTicks"}));
		const auto fraction=memory::safe_read<float>(g_shared.ctx().weapon+combat_offset({"C_CSWeaponBase","m_flPostponeFireReadyFrac"}));
		const auto next=memory::safe_read<int>(g_shared.ctx().weapon+combat_offset({"C_BasePlayerWeapon","m_nNextPrimaryAttackTick"}));
		if (!base_tick || *base_tick<=0 || *base_tick>=std::numeric_limits<int>::max()-2 || !ready_ticks || !fraction ||
			!std::isfinite(*fraction) || *fraction<0.f || *fraction>=1.f || !next || *next<0) { cancel_cock(); return; }
		const int tick=*base_tick+1, ready_tick=*ready_ticks;
		const bool ready=ready_tick>0 && (tick>ready_tick || (tick==ready_tick && *fraction==0.f));
		const bool primary_available=tick>=*next && std::int64_t(tick)-g_shared.last_shoot_tick()>=2;


		if ( ready_tick > 0 && ready_tick < std::numeric_limits<int>::max( ) && tick + 1 >= ready_tick && !this->m_revolver_shot_viable )
		{
			cancel_cock( );
			return;
		}

		if ( ready && primary_available && this->m_revolver_target_viable && this->m_revolver_shot_viable )
		{
			this->run_gun( cmd, primary_ctx, local );
			this->m_revolver_cock_ticks = 0;
			return;
		}

		if ( !primary_available )
		{
			cancel_cock( );
			return;
		}

		cmd->buttons.value |= cstypes::command_buttons::in_attack;
		if ( !this->m_revolver_cock_ticks ) cmd->buttons.changed |= cstypes::command_buttons::in_attack;
		else cmd->buttons.changed &= ~cstypes::command_buttons::in_attack;
		cmd->buttons.scroll &= ~cstypes::command_buttons::in_attack;
		cmd->message.set_attack1_start_history_index( -1 );
		++this->m_revolver_cock_ticks;
	}

	std::vector<rage::scan_hit> rage::scan_players( const math::vector3& eye, float inaccuracy, const aim_context& ctx, std::vector<candidate>& candidates ) const
	{
		std::vector<scan_hit> hits;
		hits.reserve(candidates.size() * 24);
		for ( auto& candidate : candidates )
		{
			if ( !scan_time_remaining(true) ) break;
			struct prior_scan { int index; std::size_t begin, count; };
			std::array<prior_scan, k_max_scan_records> scanned{};
			int scanned_count = 0;
			const int max_records = std::min(candidate.record_count, 4);
			for ( int i = 0; i < max_records && scan_time_remaining(true); ++i )
			{
				auto* record = candidate.records[i];
				if ( !record || !record->valid ) continue;
				const auto first = hits.size();
				const prior_scan* equivalent = nullptr;
				for ( int j = 0; j < scanned_count; ++j )
				{
					const auto* previous = candidate.records[scanned[j].index];
					const auto& context = candidate.penetration_contexts[scanned[j].index];
					if ( context && same_hitbox_pose(record->game_scene_node, record->bones, record->bone_count,
						previous->game_scene_node, previous->bones, previous->bone_count, context->hitboxes) )
					{
						equivalent = &scanned[j];
						break;
					}
				}
				if ( equivalent )
				{
					auto context = std::make_shared<shared::penetration::run_context>(*candidate.penetration_contexts[equivalent->index]);
					context->record = record;
					candidate.penetration_contexts[i] = context;
					append_reused_record_hits(hits, equivalent->begin, equivalent->count, record);
					for ( auto j = first; j < hits.size(); ++j ) hits[j].penetration_context = context;
					continue;
				}
				auto points = scan_player(eye, inaccuracy, ctx, candidate, i);
				scanned[scanned_count++] = {i, first, points.size()};
				for ( auto& hit : points ) {
					hit.geometry_index = hits.size();
					hits.push_back(std::move(hit));
				}
			}
		}
		return hits;
	}

	std::vector<rage::scan_hit> rage::scan_player( const math::vector3& eye, float inaccuracy, const aim_context& ctx, candidate& cand, int record_index ) const
	{
		auto* record = cand.records[record_index];
		if ( !cand.pawn || cand.record_count <= 0 || cand.health <= 0 )
		{
			return { };
		}

		const auto& shared_ctx = g_shared.ctx( );
		const auto& config = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );

		auto& cached_context = cand.penetration_contexts[ record_index ];
		if ( !cached_context )
		{
			if ( !cand.hitboxes || cand.hitbox_scene != record->game_scene_node ) {
				cand.hitboxes = velocity::game::query_hitboxes(record->game_scene_node);
				cand.hitbox_scene = record->game_scene_node;
			}
			cached_context=std::make_shared<shared::penetration::run_context>(g_shared.pen().prepare_target(cand.pawn,record,&*cand.hitboxes));
			cached_context->require_native_penetration=true;
			cached_context->native_trace=m_scan_native_trace;
		}

		const auto& pen_ctx = *cached_context;
		const auto& hitbox_set = pen_ctx.hitboxes;
		const auto skeleton = std::span( record->bones );

		const auto force_body = config.body_aim.value;

		std::array<int, 19> scan_order{ };
		auto scan_count{ 0 };

		if ( !force_body && config.hitboxes.values[ 0 ] )
		{
			scan_order[ scan_count++ ] = 0;
		}

		if ( config.hitboxes.values[ 1 ] )
		{
			scan_order[ scan_count++ ] = 4;
			scan_order[ scan_count++ ] = 5;
			scan_order[ scan_count++ ] = 6;
		}

		if ( config.hitboxes.values[ 2 ] )
		{
			scan_order[ scan_count++ ] = 3;
			scan_order[ scan_count++ ] = 2;
		}

		if ( config.hitboxes.values[ 3 ] )
		{
			for ( auto idx : { 13, 14, 15, 16, 17, 18 } )
			{
				scan_order[ scan_count++ ] = idx;
			}
		}

		if ( config.hitboxes.values[ 4 ] )
		{
			for ( auto idx : { 7, 8, 9, 10 } )
			{
				scan_order[ scan_count++ ] = idx;
			}
		}

		if ( config.hitboxes.values[ 5 ] )
		{
			for ( auto idx : { 11, 12 } )
			{
				scan_order[ scan_count++ ] = idx;
			}
		}

		if ( scan_count == 0 )
		{
			if ( !force_body )
			{
				scan_order[ scan_count++ ] = 0;
			}
			for ( auto idx : { 4, 5, 6, 3, 2 } )
			{
				scan_order[ scan_count++ ] = idx;
			}
		}

		struct trace_point {
			math::vector3 position;
			int hitbox_index;
			bool is_center;
		};

		std::vector<trace_point> points;
		points.reserve( static_cast<std::size_t>( scan_count ) * 12 );

		for ( auto idx = 0; idx < scan_count; ++idx )
		{
			const auto hitbox_index = scan_order[ idx ];
			const auto maximum_damage = g_shared.pen( ).scale_native_damage( g_shared.pen( ).get_weapon_data( ).damage, velocity::game::hitgroup_from_hitbox( hitbox_index ), pen_ctx );
			if ( !config.debug_multipoints.value && maximum_damage * std::clamp(shared_ctx.num_bullets, 1, 32) < cand.min_damage )
			{
				continue;
			}

			const velocity::game::hitbox_entry* hb{ nullptr };

			for ( const auto& entry : hitbox_set )
			{
				if ( entry.index == hitbox_index )
				{
					hb = &entry;
					break;
				}
			}

			if ( !hb || hb->bone < 0 || hb->bone >= record->bone_count || hb->bone >= static_cast<int>( skeleton.size( ) ) )
			{
				continue;
			}

			auto bone = skeleton[ hb->bone ];
			if ( hb->translation_only ) bone.rotation = {};
			if ( !plausible_hitbox_bone( record->origin, bone.position ) )
			{
				continue;
			}

			const auto hitbox_center = ( hb->mins + hb->maxs ) * 0.5f;
			const auto center = bone.rotation.rotate_vector( hitbox_center ) + bone.position;

			const auto first_point = points.size( );
			trace_point cp{ };
			cp.position = center;
			cp.hitbox_index = hitbox_index;
			cp.is_center = true;
			points.push_back( cp );

			if ( config.debug_multipoints.value )
			{
				m_debug_points.push_back( { center, hitbox_index, true } );
			}

			if ( config.pointscale > 0.0f )
			{
				const auto mps = this->generate_multipoints( *hb, center, bone.rotation, config.pointscale, eye, inaccuracy );
				for ( const auto& mp : mps )
				{
					const auto duplicate = std::any_of( points.begin( ) + first_point, points.end( ), [ & ]( const trace_point& point ) {
						return ( point.position - mp ).length_sqr( ) < 0.01f;
					} );
					if ( duplicate )
					{
						continue;
					}

					trace_point tp{ };
					tp.position = mp;
					tp.hitbox_index = hitbox_index;
					tp.is_center = false;
					points.push_back( tp );

					if ( config.debug_multipoints.value )
					{
						m_debug_points.push_back( { mp, hitbox_index, false } );
					}
				}
			}
		}

		if ( points.empty( ) )
		{
			return { };
		}

		std::vector<scan_hit> results;
		results.reserve( static_cast<std::size_t>( scan_count ) * 2 );


		for ( const auto& tp : points )
		{
			const auto aim = math::helpers::calculate_angle( eye, tp.position );
			const auto fov = math::helpers::angle_distance( ctx.view_angles, aim );

			if ( fov > config.max_fov )
			{
				continue;
			}

			if ( !std::isfinite( eye.x ) || !std::isfinite( eye.y ) || !std::isfinite( eye.z ) ||
				!std::isfinite( tp.position.x ) || !std::isfinite( tp.position.y ) || !std::isfinite( tp.position.z ) )
			{
				continue;
			}

			const auto hitgroup = velocity::game::hitgroup_from_hitbox( tp.hitbox_index );
			if ( !scan_time_remaining(true) ) break;
			const auto bound = g_shared.pen().evaluate(eye,tp.position,pen_ctx,0,0,
				0x1c3003,4,0.f,hitgroup,nullptr,false);
			if ( !bound || bound->damage <= 0.f || bound->damage * shared_ctx.num_bullets < cand.min_damage ) continue;
			const auto& pen = *bound;

			scan_hit h{ };
			h.position = tp.position;
			h.aim_angle = aim;
			h.damage = pen.damage;
			h.minimum_damage = cand.min_damage;
			h.penetration_context = cached_context;
			h.fov = fov;
			const auto actual = std::find_if( hitbox_set.begin(), hitbox_set.end(),
				[&]( const auto& box ) { return box.index == pen.hitbox; } );
			if ( actual == hitbox_set.end() || actual->bone < 0 || actual->bone >= record->bone_count || actual->bone >= 128 ) continue;
			h.hitbox_index = actual->index;
			h.hitgroup = pen.hitgroup;
			h.bone_index = actual->bone;
			h.hitbox = *actual;
			h.is_center = tp.is_center && actual->index == tp.hitbox_index;
			h.penetrated = pen.penetrated;
			h.pawn = cand.pawn;
			h.health = cand.health;
			h.record = record;

			results.push_back( h );
		}


		return results;
	}

	std::optional<shot_probability> rage::assess_shot( const scan_hit& hit, const math::vector3& angles,
		float inaccuracy, float spread, bool trace_world, std::optional<int> fixed_seed, bool confirm_live_hit, std::optional<int> successes_needed, bool stop_on_success ) const
	{
		if ( !hit.record || !hit.record->valid || !hit.penetration_context ||
			!finite_vector(hit.source_eye.position) || !finite_vector(angles) ) return {};
		const auto weapon = g_shared.ctx();
		if ( !weapon.valid || weapon.num_bullets < 1 || weapon.num_bullets > 32 ||
			!std::isfinite(weapon.range) || weapon.range <= 0.f ) return {};
		const auto mode = confirm_live_hit
			? memory::safe_read<int>(weapon.weapon+combat_offset({"C_CSWeaponBase","m_weaponMode"}))
			: m_scan_weapon_mode;
		if ( !mode || *mode < 0 || *mode > 1 || !m_scan_shooter ) return {};
		const auto& context = *hit.penetration_context;
		const auto& config = settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const bool ideal = m_scan_engine_no_spread || (config.nospread_enabled() && !fixed_seed);
		const bool fast_geometry = !trace_world && !fixed_seed && !ideal;
		const bool fast_world = trace_world && !fixed_seed && !ideal && !confirm_live_hit;
		const int samples = ideal || fixed_seed ? 1 : (fast_geometry ? 32 : (fast_world ? 64 : 256));
		const int stride = fast_geometry ? 8 : (fast_world ? 4 : 1);
		// Cache spread patterns per (inaccuracy, spread, recoil, weapon, mode, stride)
		// so scanning hundreds of points does not call native calculate_pattern
		// tens of thousands of times with identical inputs.
		struct spread_cache_entry {
			float inaccuracy{-1.f}, spread{-1.f}, recoil{-1.f};
			std::uint16_t item_def{};
			int num_bullets{}, mode{}, stride{}, count{};
			std::array<velocity::game::spread_pattern, 256> patterns{};
			bool valid{};
		};
		static thread_local std::unique_ptr<spread_cache_entry> cache_ptr;
		const bool use_cache = !ideal && !fixed_seed;
		if ( use_cache )
		{
			if ( !cache_ptr ) cache_ptr = std::make_unique<spread_cache_entry>();
			auto& cache = *cache_ptr;
			if ( !cache.valid || cache.inaccuracy != inaccuracy || cache.spread != spread ||
				cache.recoil != weapon.recoil_index || cache.item_def != weapon.item_def_idx ||
				cache.num_bullets != weapon.num_bullets || cache.mode != *mode ||
				cache.stride != stride || cache.count < samples )
			{
				cache.valid = true;
				cache.inaccuracy = inaccuracy;
				cache.spread = spread;
				cache.recoil = weapon.recoil_index;
				cache.item_def = weapon.item_def_idx;
				cache.num_bullets = weapon.num_bullets;
				cache.mode = *mode;
				cache.stride = stride;
				cache.count = samples;
				for ( int s = 0; s < samples; ++s )
				{
					const auto p = g_shared.calculate_pattern(s * stride, inaccuracy, spread,
						weapon.recoil_index, weapon.item_def_idx, weapon.num_bullets, *mode);
					if ( !p ) { cache.valid = false; break; }
					cache.patterns[s] = *p;
				}
			}
		}
		math::vector3 forward{}, left{}, up{};
		math::helpers::angle_vectors_left(angles, &forward, &left, &up);
		return evaluate_shot(samples, hit.minimum_damage,
			[&](int sample) -> std::optional<velocity::game::spread_pattern> {
				if ( (trace_world || (sample & 7) == 0) && !scan_time_remaining(false) ) return {};
				if ( ideal ) { velocity::game::spread_pattern zero; zero.count = weapon.num_bullets; return zero; }
				if ( use_cache && cache_ptr && cache_ptr->valid ) return cache_ptr->patterns[sample];
				return g_shared.calculate_pattern(fixed_seed.value_or(sample * stride), inaccuracy, spread,
					weapon.recoil_index, weapon.item_def_idx, weapon.num_bullets, *mode);
			},
			[&](int, int, const math::vector2& offset) -> std::optional<float> {
				if ( trace_world && weapon.num_bullets > 1 && !scan_time_remaining() ) return {};
				const auto direction = (forward + left*offset.x + up*offset.y).normalized();
				if ( !finite_vector(direction) ) return {};
				const auto result = g_shared.pen().evaluate(hit.source_eye.position,
					hit.source_eye.position + direction*weapon.range, context, m_scan_shooter, m_scan_team,
					0x1c3003, 4, successes_needed && weapon.num_bullets == 1 ? hit.minimum_damage : 0.f, -1,
					trace_world ? m_scan_line_batch : nullptr, trace_world, confirm_live_hit);
				return result ? std::optional{result->damage} : std::nullopt;
			},float(hit.health),successes_needed,stop_on_success);
	}

	std::vector<rage::target> rage::rank_targets( const aim_context& ctx, const std::vector<scan_hit>& hits, float inaccuracy ) const
	{
		std::vector<target> ranked;
		ranked.reserve(hits.size());
		const auto& config = settings::g_combat.m_ragebot.get_group(g_shared.ctx().weapon_type);
		const float required = std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value, 0, 100) / 100.f;
		std::vector<std::optional<shot_probability>> geometry(hits.size());
		const shared::lagcomp::record* checked_record = nullptr;
		bool record_valid = false;
		for ( std::size_t i = 0; i < hits.size() && scan_time_remaining(true); ++i ) {
			const auto& hit = hits[(i + m_scan_offset) % hits.size()];
			if (hit.record != checked_record) {
				checked_record = hit.record;
				record_valid = checked_record && checked_record->valid &&
					(checked_record->extrapolated || checked_record->is_valid());
			}
			if (!record_valid) continue;
			auto& estimate = geometry[hit.geometry_index];
			if ( !estimate ) estimate = assess_shot(hit, hit.aim_angle, inaccuracy, ctx.spread, false);
			if ( !estimate ) { ++m_unavailable_samples; continue; }
			target choice;
			choice.hit = hit;
			choice.weapon = g_shared.ctx().weapon;
			choice.hitchance = estimate->chance;
			// Mark observed poses, but let world-traced shot quality decide; a
			// historical or extrapolated record that is lethal must not be
			// suppressed by a weaker live geometry hit.
			choice.rank = {estimate->chance >= required, hit.record->current_pose,
				estimate->lethal_chance > 0.f && estimate->lethal_chance >= required, hit.is_center, !hit.penetrated,
				estimate->chance, estimate->effective_damage, hit.fov, hit.record->tick};
			choice.rank.lethal_chance=estimate->lethal_chance;
			choice.rank.extrapolated=hit.record->extrapolated;
			choice.valid = choice.rank.valid();
			if ( choice.valid ) ranked.push_back(std::move(choice));
		}
		std::stable_sort(ranked.begin(), ranked.end(), [](const target& a, const target& b) { return better_shot(a.rank,b.rank); });
		return ranked;
	}

	bool rage::trace_scan_point( scan_hit& hit ) const
	{
		if ( !hit.penetration_context ) return false;
		shared::penetration::result pilot{};
		const auto bullets = std::clamp(g_shared.ctx().num_bullets,1,32);
		if ( !g_shared.pen().run(hit.source_eye.position,hit.position,*hit.penetration_context,m_scan_shooter,m_scan_team,
			pilot,0x1c3003,4,hit.minimum_damage/bullets,-1,m_scan_line_batch) ||
			pilot.damage*bullets < hit.minimum_damage ) return false;
		hit.damage = pilot.damage;
		hit.penetrated = pilot.penetrated;
		if ( pilot.hitgroup > 0 ) hit.hitgroup = pilot.hitgroup;
		return true;
	}

	rage::target rage::refine_best( std::vector<target>& ranked, float inaccuracy, float spread, bool force, bool gate_only ) const
	{
		const auto& config=settings::g_combat.m_ragebot.get_group(g_shared.ctx().weapon_type);
		const float required=std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value,0,100)/100.f;
		int evaluated_world = 0;
		const bool allow_seed_pass = force || config.seed_check_enabled();
		const auto found=refine_sorted_shots(ranked,allow_seed_pass,[&] { return evaluated_world < 4 && scan_time_remaining(); },
			[&](target& choice) -> std::optional<shot_probability> {
				if ( !trace_scan_point(choice.hit) ) return {};
				++evaluated_world;
				const int samples = m_scan_engine_no_spread || config.nospread_enabled() ? 1 : 64;
				const int percent = std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value, 0, 100);
				const auto needed = (force || config.seed_check_enabled()) ? std::optional<int>{} : std::optional{(samples * percent + 99) / 100};
				const auto result = assess_shot(choice.hit,choice.hit.aim_angle,inaccuracy,spread,true,{},false,needed,gate_only);
				if (result && needed && result->successes < *needed) return {};
				if ( !result && !m_scan_deferred ) ++m_unavailable_samples;
				return result;
			},
			[&](target& choice,const shot_probability& result) {
				choice.hitchance=result.chance;
				choice.rank.chance=result.chance;
				choice.rank.passes=result.chance>=required;
				choice.rank.lethal=result.lethal_chance>0.f && result.lethal_chance>=required;
				choice.rank.lethal_chance=result.lethal_chance;
				choice.rank.expected_damage=result.effective_damage;
				choice.rank.direct=!choice.hit.penetrated;
			});
		return found ? ranked.front() : target{};
	}

	rage::target rage::refine_aim_point( const target& original, const aim_context& ctx, float inaccuracy, float spread ) const
	{
		// Restore the dump's scan -> successful-ray centroid -> rescan chain.
		// Only the selected plan is probed, once per command; full native seed
		// probability below decides whether the adjustment may replace it.
		if (!original.valid || !original.hit.record || !original.hit.penetration_context ||
			!std::isfinite(inaccuracy) || inaccuracy<0.f || !std::isfinite(spread) || spread<0.f ||
			(original.evaluation && original.hitchance>=1.f && original.rank.lethal_chance>=1.f)) return original;
		const auto& weapon=g_shared.ctx();
		if (!weapon.valid || weapon.num_bullets!=1) return original;
		const auto& config=settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const auto& context=*original.hit.penetration_context;
		if (context.geometry_count<1 || context.geometry_count>int(context.geometry.size())) return original;
		const auto eye=original.hit.source_eye.position;
		math::vector3 forward{},left{},up{};
		math::helpers::angle_vectors_left(original.hit.aim_angle,&forward,&left,&up);
		const auto cone=inaccuracy+spread;
		if (!std::isfinite(cone) || cone<=0.f) return original;
		aim_ray_centroid centroid;

		for (const auto& sample:refinement_disk()) {
			if ( !scan_time_remaining() ) return original;
			const auto direction=(forward+left*(sample.x*cone)+up*(sample.y*cone)).normalized();
			const auto result=g_shared.pen().evaluate(eye,eye+direction*weapon.range,context,m_scan_shooter,m_scan_team,
				0x1c3003,4,0.f,-1,m_scan_line_batch,true);
			if ( !result ) return original;
			if ( result->hitbox == original.hit.hitbox_index && result->damage >= original.hit.minimum_damage &&
				!centroid.add(direction,result->damage,float(original.hit.health)) ) return original;
		}
		const auto point=centroid.project(eye,original.hit.position);
		if (!point || (*point-original.hit.position).length_sqr()<.0001f) return original;
		// Keep proposals inside the configured interior of the same hitbox.
		const auto shape=std::find_if(context.geometry.begin(),context.geometry.begin()+context.geometry_count,
			[&](const auto& item){return item.index==original.hit.hitbox_index;});
		if ( shape == context.geometry.begin()+context.geometry_count ) return original;
		auto core=*shape;
		const float scale=std::clamp(config.pointscale/100.f,0.f,.98f);
		const auto center=(core.start+core.end)*.5f;
		core.start=center+(core.start-center)*scale; core.end=center+(core.end-center)*scale; core.radius*=scale;
		const auto middle=(core.mins+core.maxs)*.5f;
		core.mins=middle+(core.mins-middle)*scale; core.maxs=middle+(core.maxs-middle)*scale;

		const auto spread_shift = *point - original.hit.position;
		const float required = std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value,0,100)/100.f;
		const auto rank = [&](target& choice, const shot_probability& estimate) {
			choice.rank.passes=estimate.chance>=required;
			choice.rank.chance=estimate.chance;
			choice.rank.expected_damage=estimate.effective_damage;
			choice.rank.lethal=estimate.lethal_chance>0.f && estimate.lethal_chance>=required;
			choice.rank.lethal_chance=estimate.lethal_chance;
		};
		auto best = original;
		for ( const float blend : { 1.f, .5f, 1.5f } )
		{
			auto candidate = original;
			candidate.hit.position = original.hit.position + spread_shift * blend;
			const auto aim = math::helpers::calculate_angle(eye,candidate.hit.position);
			const auto fov = math::helpers::angle_distance(ctx.view_angles,aim);
			if ( !std::isfinite(fov) || fov > config.max_fov ) continue;
			math::vector3 direction{};
			math::helpers::angle_vectors_left(aim,&direction);
			float fraction=1.f;
			if ( !core.intersect(eye,direction*weapon.range,fraction) ) continue;

			candidate.hit.aim_angle = aim;
			candidate.hit.fov = fov;
			candidate.hit.is_center = false;
			candidate.rank.center = false;
			candidate.rank.fov = fov;
			candidate.rank.direct = true;
			const auto bound = assess_shot(candidate.hit,aim,inaccuracy,spread,false);
			if ( !bound ) continue;
			rank(candidate,*bound);
			if ( bound->chance < best.hitchance || !better_shot(candidate.rank,best.rank) ) continue;

			const auto central = g_shared.pen().evaluate(eye,eye+direction*weapon.range,context,m_scan_shooter,m_scan_team,
				0x1c3003,4,0.f,-1,m_scan_line_batch,true);
			if ( !central || central->hitbox != original.hit.hitbox_index || central->damage < original.hit.minimum_damage ) continue;
			const auto estimate = assess_shot(candidate.hit,aim,inaccuracy,spread,true);
			if ( !estimate || estimate->chance < best.hitchance ) continue;
			rank(candidate,*estimate);
			candidate.rank.direct = !central->penetrated;
			if ( !better_shot(candidate.rank,best.rank) ) continue;
			candidate.evaluation = *estimate;
			candidate.hitchance = estimate->chance;
			candidate.hit.damage = central->damage;
			candidate.hit.penetrated = central->penetrated;
			best = std::move(candidate);
		}
		return best;
	}

	float rage::get_standing_inaccuracy( const velocity::game::local_player& local, const aim_context& ctx ) const
	{
		auto velocity = local.velocity;
		velocity.z = 0.0f;

		const auto speed = velocity.length_2d( );
		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;

		if ( speed > ctx.accurate_threshold )
		{
			return g_shared.get_inaccuracy_at_velocity( local_pawn, velocity );
		}

		const auto& shared_ctx = g_shared.ctx( );
		if ( !shared_ctx.weapon_vdata )
		{
			return ctx.predicted_inaccuracy;
		}

		const auto inaccuracy_stand = memory::safe_read<float>(
			shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyStand" } ) ).value_or( 0.0f );
		return std::max( inaccuracy_stand, g_shared.get_inaccuracy_at_velocity( local_pawn, velocity ) );
	}

	std::vector<rage::scan_hit> rage::scan_taser( const math::vector3& eye, const aim_context& ctx, std::vector<candidate>& candidates, const velocity::game::local_player& local ) const
	{
		const auto& shared_ctx = g_shared.ctx( );
		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;

		std::vector<scan_hit> results;

		for ( auto& cand : candidates )
		{
			for ( auto ri = 0; ri < cand.record_count; ++ri )
			{
				auto* record = cand.records[ ri ];
				// Taser validation uses the live engine trace. Historical and
				// extrapolated bones are not installed into that collision model, so
				// accepting them would aim at a pose the server cannot reproduce.
				if ( !record || !record->valid || !record->current_pose )
				{
					continue;
				}

				const auto game_scene_node = memory::safe_read<std::uintptr_t>(
					cand.pawn + combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) ).value_or( 0 );
				if ( !game_scene_node )
				{
					continue;
				}

				const auto hitbox_set = velocity::game::query_hitboxes( game_scene_node );
				if ( hitbox_set.count <= 0 )
				{
					continue;
				}

				const auto skeleton = std::span( record->bones );

				for ( auto i = 0; i < hitbox_set.count; ++i )
				{
					const auto& hb = hitbox_set.entries[ i ];
					if ( hb.bone < 0 || hb.bone >= record->bone_count || hb.bone >= static_cast<int>( skeleton.size( ) ) )
					{
						continue;
					}

					auto bone = skeleton[ hb.bone ];
					if ( hb.translation_only ) bone.rotation = {};
					if ( !plausible_hitbox_bone( record->origin, bone.position ) )
					{
						continue;
					}

					const auto center = bone.rotation.rotate_vector( ( hb.mins + hb.maxs ) * 0.5f ) + bone.position;
					const auto aim = math::helpers::calculate_angle( eye, center );
					const auto fov = math::helpers::angle_distance( ctx.view_angles, aim );

					if ( fov > settings::g_combat.m_zeusbot.max_fov )
					{
						continue;
					}

					math::vector3 forward{ };
					math::helpers::angle_vectors_left( aim, &forward );

					const auto trace = this->trace_taser_hit( eye, forward, shared_ctx.range * 0.85f, cand.pawn, local_pawn );
					if ( trace.hit_entity != cand.pawn )
					{
						continue;
					}

					const auto dist = ( center - eye ).length( );
					const auto range_fraction = dist / shared_ctx.range;

					scan_hit h{ };
					h.position = center;
					h.aim_angle = aim;
					h.damage = 500.0f;
					h.score = ( 10000.0f - dist ) * ( range_fraction > 0.92f ? 0.8f : 1.0f );
					h.fov = fov;
					h.hitbox_index = hb.index;
					h.hitgroup = velocity::game::hitgroup_from_hitbox( hb.index );
					h.bone_index = hb.bone;
					h.hitbox = hb;
					h.is_center = true;
					h.pawn = cand.pawn;
					h.health = cand.health;
					h.record = record;

					results.push_back( h );
				}

			}
		}

		return results;
	}

	rage::knife_info rage::get_knife_info( const velocity::game::local_player& local ) const
	{
		const auto& shared_ctx = g_shared.ctx( );
		const auto entities = velocity::game::runtime_entities( );
		const auto ctrl_rec = entities ? entities->by_handle( local.controller_handle ) : std::nullopt;
		const auto local_controller = ctrl_rec ? ctrl_rec->object : 0;

		const auto tick_base = local_controller
			? memory::safe_read<int>( local_controller + combat_offset( { "CBasePlayerController", "m_nTickBase" } ) ).value_or( 0 )
			: 0;
		const auto next_primary = memory::safe_read<int>( shared_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick" } ) ).value_or( 0 );
		const auto next_secondary = memory::safe_read<int>( shared_ctx.weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextSecondaryAttackTick" } ) ).value_or( 0 );
		const auto last_shot_time = memory::safe_read<float>( shared_ctx.weapon + combat_offset( { "C_CSWeaponBase", "m_fLastShotTime" } ) ).value_or( 0.0f );
		const auto cur_time = static_cast<float>( tick_base ) * cstypes::tick_interval;

		return knife_info{
			.can_slash = tick_base >= next_primary,
			.can_stab = tick_base >= next_secondary,
			.charged = ( cur_time - last_shot_time ) > 0.4f,
			.armor_ratio = memory::safe_read<float>( shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flArmorRatio" } ) ).value_or( 0.0f )
		};
	}

	std::vector<rage::scan_hit> rage::scan_knife( const math::vector3& eye, const aim_context& ctx, const knife_info& info, std::vector<candidate>& candidates, const velocity::game::local_player& local ) const
	{
		constexpr auto stab_range{ 50.0f };
		constexpr auto slash_range{ 66.0f };

		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;

		std::vector<scan_hit> results;

		for ( auto& cand : candidates )
		{
			const auto eye_angles = memory::safe_read<math::vector3>(
				cand.pawn + combat_offset( { "C_CSPlayerPawn", "m_angEyeAngles" } ) ).value_or( math::vector3{ } );
			const auto hp = static_cast<float>( cand.health );

			const auto frontal_slash_dmg = this->get_knife_damage( info.charged ? 40.0f : 25.0f, cand.armor, info.armor_ratio );
			const auto frontal_stab_dmg = this->get_knife_damage( 65.0f, cand.armor, info.armor_ratio );
			const auto frontal_can_kill = ( info.can_slash && frontal_slash_dmg >= hp ) || ( info.can_stab && frontal_stab_dmg >= hp );

			for ( auto ri = 0; ri < cand.record_count; ++ri )
			{
				auto* record = cand.records[ ri ];
				// Knife traces have the same live-pose limitation as taser traces;
				// do not choose a historical/extrapolated record that is never checked
				// against the engine collision model before the swing is sent.
				if ( !record || !record->valid || !record->current_pose )
				{
					continue;
				}

				const auto game_scene_node = memory::safe_read<std::uintptr_t>(
					cand.pawn + combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) ).value_or( 0 );
				if ( !game_scene_node )
				{
					continue;
				}

				const auto hitbox_set = velocity::game::query_hitboxes( game_scene_node );
				if ( hitbox_set.count <= 0 )
				{
					continue;
				}

				const auto skeleton = std::span( record->bones );

				auto backstab{ false };
				{
					const auto delta = record->origin - eye;
					const auto dist_2d = std::sqrtf( delta.x * delta.x + delta.y * delta.y );

					if ( dist_2d > 0.001f )
					{
						const auto dir_x = delta.x / dist_2d;
						const auto dir_y = delta.y / dist_2d;

						math::vector3 body_forward{ };
						math::helpers::angle_vectors_left( record->rotation, &body_forward );

						math::vector3 eye_forward{ };
						math::helpers::angle_vectors_left( eye_angles, &eye_forward );

						backstab = ( dir_x * body_forward.x + dir_y * body_forward.y ) > 0.475f ||
							( dir_x * eye_forward.x + dir_y * eye_forward.y ) > 0.475f;
					}
				}

				const auto wait_for_backstab = backstab && !frontal_can_kill;

				for ( auto i = 0; i < hitbox_set.count; ++i )
				{
					const auto& hb = hitbox_set.entries[ i ];
					if ( hb.bone < 0 || hb.bone >= record->bone_count || hb.bone >= static_cast<int>( skeleton.size( ) ) )
					{
						continue;
					}

					auto bone = skeleton[ hb.bone ];
					if ( hb.translation_only ) bone.rotation = {};
					if ( !plausible_hitbox_bone( record->origin, bone.position ) )
					{
						continue;
					}

					const auto center = bone.rotation.rotate_vector( ( hb.mins + hb.maxs ) * 0.5f ) + bone.position;
					const auto dist = ( center - eye ).length( );
					const auto max_reach = info.can_slash ? slash_range : stab_range;

					if ( dist > max_reach )
					{
						continue;
					}

					const auto aim = math::helpers::calculate_angle( eye, center );
					const auto fov = math::helpers::angle_distance( ctx.view_angles, aim );

					if ( fov > settings::g_combat.m_knifebot.max_fov )
					{
						continue;
					}

					math::vector3 forward{ };
					math::helpers::angle_vectors_left( aim, &forward );

					for ( const auto try_stab : { true, false } )
					{
						if ( try_stab && !info.can_stab )
						{
							continue;
						}
						if ( !try_stab && !info.can_slash )
						{
							continue;
						}

						const auto reach = try_stab ? stab_range : slash_range;
						if ( dist > reach )
						{
							continue;
						}

						const auto raw_dmg = try_stab ? ( backstab ? 180.0f : 65.0f ) : ( backstab ? 90.0f : ( info.charged ? 40.0f : 25.0f ) );
						const auto damage = this->get_knife_damage( raw_dmg, cand.armor, info.armor_ratio );
						const auto can_kill = damage >= hp;

						if ( wait_for_backstab && !can_kill )
						{
							continue;
						}

						const auto trace = this->trace_knife_hit( eye, forward, reach, cand.pawn, local_pawn );
						if ( trace.hit_entity != cand.pawn )
						{
							continue;
						}

						const auto reach_margin = 1.0f - ( dist / reach );

						scan_hit h{ };
						h.position = center;
						h.aim_angle = aim;
						h.damage = damage;
						h.score = can_kill ? ( 10000.0f + damage * reach_margin ) : ( damage * 100.0f * reach_margin );
						h.fov = fov;
						h.hitbox_index = hb.index;
						h.hitgroup = velocity::game::hitgroup_from_hitbox( hb.index );
						h.bone_index = hb.bone;
						h.hitbox = hb;
						h.is_center = true;
						h.is_backstab = backstab;
						h.attack_type = try_stab ? 1 : 0;
						h.pawn = cand.pawn;
						h.health = cand.health;
						h.record = record;

						results.push_back( h );
						break;
					}
				}

			}
		}

		return results;
	}

	bool rage::fire_gun( velocity::game::native_command* cmd, const target& planned, bool force_available, const math::vector3& shoot_eye, const velocity::game::local_player& local, bool allow_fire )
	{
		auto tgt = planned;
		if ( !cmd || !tgt.hit.record || !tgt.hit.record->valid )
		{
			return false;
		}
		if (tgt.weapon != g_shared.ctx().weapon) return false;
		const auto shot_entities = velocity::game::runtime_entities( );
		const auto shot_pawn = shot_entities ? shot_entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto current_eye = shot_pawn ? g_shared.get_eye_position( shot_pawn->object ) : math::vector3{ INFINITY, INFINITY, INFINITY };
		const auto target_pawn = shot_entities ? shot_entities->by_handle( tgt.hit.record->pawn_handle ) : std::nullopt;
		if ( !target_pawn ) return false;
		const auto target_status = validate_shot_target( target_pawn->object, tgt.hit.pawn, tgt.hit.record->game_scene_node,
			combat_offset( { "C_BaseEntity", "m_iHealth" } ), combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) );
		if ( target_status != shot_target_status::valid ) return false;
		if ( memory::safe_read<std::uint8_t>( tgt.hit.record->game_scene_node + combat_offset( { "CGameSceneNode", "m_bDormant" } ) ) != 0 ) return false;
		if ( !std::isfinite( shoot_eye.x ) || !std::isfinite( shoot_eye.y ) || !std::isfinite( shoot_eye.z ) ||
			 !std::isfinite( current_eye.x ) || !std::isfinite( current_eye.y ) || !std::isfinite( current_eye.z ) ||
			 shoot_eye.length_sqr( ) < .01f || ( shoot_eye - current_eye ).length_sqr( ) > 128.f * 128.f ||
			 ( !tgt.hit.record->extrapolated && !tgt.hit.record->is_valid( ) ) ) return false;
		auto& weapon_state = g_shared.ctx( );
		// UpdateAccuracyPenalty() before querying inaccuracy so the predicted
		// inaccuracy matches the engine's actual firing inaccuracy (fixes spread-input mismatch).
		weapon_state.inaccuracy = g_shared.get_inaccuracy( true );
		weapon_state.spread = g_shared.get_spread( );
		const auto live_recoil=memory::safe_read<float>(weapon_state.weapon+combat_offset({"C_CSWeaponBase","m_flRecoilIndex"}));
		if (!live_recoil || !std::isfinite(*live_recoil) || *live_recoil<0.f) return false;
		weapon_state.recoil_index=*live_recoil;
		if ( !std::isfinite( weapon_state.inaccuracy ) || weapon_state.inaccuracy < 0.f ||
			!std::isfinite( weapon_state.spread ) || weapon_state.spread < 0.f ) return false;
		const auto& shot_group = settings::g_combat.m_ragebot.get_group( weapon_state.weapon_type );
		const auto health = memory::safe_read<int>(target_pawn->object + combat_offset({"C_BaseEntity", "m_iHealth"}));
		if (!health || *health <= 0 || !tgt.hit.penetration_context ||
			tgt.hit.penetration_context->target_pawn != target_pawn->object) return false;
		auto damage_context = std::make_shared<shared::penetration::run_context>(*tgt.hit.penetration_context);
		if (!g_shared.pen().refresh_target_damage(*damage_context)) return false;
		tgt.hit.health = *health;
		tgt.hit.minimum_damage = get_min_damage(shot_group, *health, shot_group.min_damage_override.value);
		tgt.hit.penetration_context = std::move(damage_context);
		const int required_percent=std::clamp(shot_group.hitchance_override.value ? shot_group.hitchance_override_value.value : shot_group.hitchance.value,0,100);
		bool was_forced=false;
		const auto rewind = settings::g_combat.m_ragebot.backtrack.value && !tgt.hit.record->current_pose && !tgt.hit.record->extrapolated;
		if ( !velocity::game::prepare_command_history( *cmd ) )
		{
			return false;
		}

		auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
		const auto history_index = cmd->message.input_history_size( ) - 1;
		auto* entry = cmd->message.mutable_input_history( history_index );
		auto* shot_angles = entry ? entry->mutable_view_angles() : nullptr;
		if ( !shot_angles ) return false;

		const auto ctrl_rec = shot_entities->by_handle( local.controller_handle );
		const auto local_controller = ctrl_rec ? ctrl_rec->object : 0;
		const auto local_pawn = shot_pawn ? shot_pawn->object : 0;
		const auto active=memory::safe_read<std::uint32_t>(weapon_state.weapon_services+combat_offset({"CPlayer_WeaponServices","m_hActiveWeapon"}));
		const auto live_weapon=active ? shot_entities->by_handle(*active) : std::nullopt;
		if (!live_weapon || live_weapon->object != weapon_state.weapon ||
			!g_shared.can_shoot(cmd,local_controller,weapon_state.item_def_idx != 64)) return false;


		const auto tick_base = local_controller
			? memory::safe_read<int>( local_controller + combat_offset( { "CBasePlayerController", "m_nTickBase" } ) ).value_or( 0 )
			: 0;
		auto& shared_ctx = g_shared.ctx( );
		const auto& config = shot_group;
		// The firing sample already carries the local player clock. The target's
		// render clock is independent of the time used for punch and spread.
		const auto stamp_tick = entry->has_player_tick_count() ? entry->player_tick_count() : tick_base;
		const auto stamp_frac = entry->has_player_tick_fraction() ? entry->player_tick_fraction() : 0.f;
		if (stamp_tick <= 0 || !std::isfinite(stamp_frac) || stamp_frac < 0.f || stamp_frac >= 1.f) return false;

		const auto native_punch = velocity::game::native_shot_punch( local_pawn, stamp_tick, stamp_frac );
		if (!native_punch) { ++m_unavailable_samples; m_decision=shot_decision::unavailable; return false; }
		const auto shot_punch=*native_punch;
		const bool nospread_mode = config.nospread_enabled();
		const bool seed_check_mode = config.seed_check_enabled();
		auto aim_angle = nospread_mode ? math::helpers::calculate_angle( shoot_eye, tgt.hit.position ) : tgt.hit.aim_angle;
		if ( !std::isfinite( shot_punch.x ) || !std::isfinite( shot_punch.y ) )
		{
			return false;
		}

		auto distribution_inaccuracy = weapon_state.inaccuracy;
		if ( !nospread_mode )
		{
			const auto flags = memory::safe_read<std::uint32_t>(local_pawn + combat_offset({"C_BaseEntity","m_fFlags"}));
			if ( !flags ) return false;
			if ( !(*flags & 1u) )
			{
				const auto gravity = velocity::game::latest_convars().gravity;
				const auto velocity = memory::safe_read<math::vector3>(local_pawn + combat_offset({"C_BaseEntity","m_vecAbsVelocity"}));
				if ( !gravity || !velocity || !std::isfinite(*gravity) || *gravity < 0.f ) return false;
				auto projected = *velocity;
				projected.z -= *gravity * cstypes::tick_interval;
				const auto estimate = g_shared.get_inaccuracy_at_velocity(local_pawn, projected);
				if ( !std::isfinite(estimate) || estimate < 0.f ) return false;
				distribution_inaccuracy = std::max(distribution_inaccuracy, estimate);
			}
		}
		else
		{
			const auto corrected = g_shared.find_spread_correction(aim_angle, stamp_tick, shot_punch);
			if ( !corrected ) return false;
			aim_angle = *corrected;
		}

		auto emitted=make_shot_angles(aim_angle,shot_punch);
		if ( !emitted ) return false;
		aim_angle=emitted->bullet;

		// Do not let the cooperative scan deadline abort final confirmation of an
		// already-selected shot.
		struct deadline_guard {
			std::chrono::steady_clock::time_point& slot;
			std::chrono::steady_clock::time_point saved;
			~deadline_guard() { slot = saved; }
		} clear_deadline{ m_scan_deadline, m_scan_deadline };
		m_scan_deadline = {};

		const bool engine_no_spread = velocity::game::latest_convars().weapon_accuracy_nospread.value_or(false);
		const bool use_seed_check = !engine_no_spread && (nospread_mode || seed_check_mode);
		std::optional<int> fixed_seed;
		if ( !engine_no_spread )
		{
			const auto seed = velocity::game::native_spread_seed(aim_angle,stamp_tick);
			if ( use_seed_check && !seed ) { ++m_unavailable_samples; m_decision=shot_decision::unavailable; return false; }
			if ( seed ) fixed_seed = static_cast<int>(*seed);
		}
		// Mode 0 (none): confirm center aimed ray (zero spread) + hitchance gate.
		// Mode 1 (seed check) & Mode 2 (nospread): validate exact outgoing fixed_seed.
		const auto confirm_seed = use_seed_check ? fixed_seed : std::optional<int>{0};
		const float confirm_inaccuracy = use_seed_check ? weapon_state.inaccuracy : 0.f;
		const float confirm_spread = use_seed_check ? weapon_state.spread : 0.f;
		const auto emitted_shot = assess_shot(tgt.hit,aim_angle,confirm_inaccuracy,confirm_spread,true,confirm_seed,true);
		if ( !emitted_shot ) { m_decision=shot_decision::unavailable; return false; }
		if ( emitted_shot->successes == 0 ) return false;

		// The final history eye and current local eye can straddle a corner
		// or a hitbox edge. Validate the same emitted angles from both origins.
		if ( (shoot_eye - current_eye).length_sqr() > .03125f * .03125f )
		{
			auto live_origin_hit = tgt.hit;
			live_origin_hit.source_eye.position = current_eye;
			const auto live_shot = assess_shot(live_origin_hit,aim_angle,confirm_inaccuracy,confirm_spread,true,confirm_seed,true);
			if ( !live_shot || live_shot->successes == 0 ) return false;
		}

		if ( !engine_no_spread && !nospread_mode && !seed_check_mode )
		{
			const int dist_samples = (tgt.evaluation && tgt.evaluation->samples >= 64) ? tgt.evaluation->samples : 64;
			const int successes_needed = (dist_samples * required_percent + 99) / 100;
			const bool can_reuse = tgt.evaluation && tgt.evaluation->samples >= 64 &&
				distribution_inaccuracy <= weapon_state.inaccuracy + 1e-5f &&
				tgt.hit.minimum_damage <= planned.hit.minimum_damage + 1e-5f &&
				(aim_angle - planned.hit.aim_angle).length_sqr() < 1e-6f;
			const auto distribution = can_reuse
				? tgt.evaluation
				: assess_shot(tgt.hit,aim_angle,distribution_inaccuracy,weapon_state.spread,true,{},false,successes_needed);
			if ( !distribution ) { m_decision=shot_decision::unavailable; return false; }
			was_forced = distribution->successes < successes_needed;
			if ( was_forced && !force_available ) return false;
		}
		m_revolver_target_viable=true;
		const bool delay_ready = m_fire_delay.observe(tgt.hit.record->pawn_handle,weapon_state.weapon,
			settings::g_combat.m_ragebot.fire_delay_ms.value);
		m_revolver_shot_viable=delay_ready;
		if ( !allow_fire || !delay_ready ) { m_decision=shot_decision::delaying; return true; }
		if ( fixed_seed )
			velocity::game::record_spread_diagnostic(cmd->number,stamp_tick,local_pawn,weapon_state.weapon,
				aim_angle,shot_punch,shoot_eye,tgt.hit.position,weapon_state.item_def_idx,
				weapon_state.inaccuracy,weapon_state.spread,weapon_state.recoil_index);

		auto shot_pose=m_shot_pose;
		if ( !shot_pose && !settings::g_combat.m_antiaim.enabled.value )
			shot_pose=math::vector3{89.f,std::remainder(emitted->history.y+180.f,360.f),0.f};
		if ( settings::g_combat.m_antiaim.hide_shots.value ) {
			emitted->base=antiaim_logic::hide_shot_angles(emitted->history,shot_pose,0);
			emitted->hidden=distinct_shot_pose(emitted->base,emitted->history);
		}
		m_pending_angles=*emitted;
		this->m_firing_this_tick = true;
		m_pending_shot_tick=tick_base;
		m_pending_shot_time=shared_ctx.current_time;
		m_pending_melee=false;
		m_decision=shot_decision::proposed;

		const auto attack = this->m_revolver_secondary
			? cstypes::command_buttons::in_second_attack
			: cstypes::command_buttons::in_attack;
		m_pending_attack=attack;

		{
			// Hide Shots: keep all earlier subtick history entries on the AA pose so
			// only the firing sample carries the real aim angles.
			if ( emitted->hidden && history_index > 0 )
			{
				for ( int hi = 0; hi < history_index; ++hi )
				{
					if ( auto* prior = cmd->message.mutable_input_history( hi ) )
					{
						if ( auto* pva = prior->mutable_view_angles( ) )
						{
							pva->set_x( emitted->base.x );
							pva->set_y( emitted->base.y );
							pva->set_z( emitted->base.z );
						}
					}
				}
			}
			// Only the attack sample was evaluated at this eye and player clock.
			shot_angles->set_x(emitted->history.x);
			shot_angles->set_y(emitted->history.y);
			shot_angles->set_z(emitted->history.z);
			if ( rewind )
				g_shared.apply_backtrack(*entry, *tgt.hit.record, shot_entities->handle_index(target_pawn->handle));

			cmd->buttons.value |= attack;
			cmd->buttons.changed |= attack;
			// Physical mouse input uses scroll only for wheel events; it is not
			// part of a normal primary-fire edge.
			if ( this->m_revolver_secondary ) cmd->message.set_attack2_start_history_index( history_index );
			else cmd->message.set_attack1_start_history_index( history_index );
			features::misc::shot_geometry geometry;
			geometry.eye=shoot_eye; geometry.target=tgt.hit.position; geometry.velocity=tgt.hit.record->velocity; geometry.expected_hitbox=tgt.hit.hitbox_index;
			geometry.extrapolated=tgt.hit.record->extrapolated; geometry.backtrack=rewind; geometry.forced=was_forced;
			velocity::debug::log("[rage] proposed command=%d player_tick=%d player_frac=%.4f pose=%s record_time=%.4f hitbox=%d center=%d health=%d min_damage=%.1f point_damage=%.1f seed_damage=%.1f forced=%d",
				cmd->number, stamp_tick, stamp_frac, rewind ? "backtrack" : geometry.extrapolated ? "extrapolated" : "current",
				tgt.hit.record->simulation_time, tgt.hit.hitbox_index, int(tgt.hit.is_center), tgt.hit.health, tgt.hit.minimum_damage,
				tgt.hit.damage, emitted_shot->expected_damage, int(was_forced));
			velocity::debug::log("[rage] ray command=%d eye=(%.3f,%.3f,%.3f) live_eye=(%.3f,%.3f,%.3f) target=(%.3f,%.3f,%.3f) angle=(%.4f,%.4f,%.4f) seed=%u inaccuracy=%.6f spread=%.6f",
				cmd->number,shoot_eye.x,shoot_eye.y,shoot_eye.z,current_eye.x,current_eye.y,current_eye.z,
				tgt.hit.position.x,tgt.hit.position.y,tgt.hit.position.z,aim_angle.x,aim_angle.y,aim_angle.z,
				static_cast<unsigned>(fixed_seed.value_or(0)),weapon_state.inaccuracy,weapon_state.spread);
			if ( !nospread_mode && shared_ctx.inaccuracy >= 0.f && shared_ctx.spread >= 0.f )
				geometry.spread_tangent = shared_ctx.inaccuracy + shared_ctx.spread;
			geometry.hitboxes=velocity::game::query_hitboxes( tgt.hit.record->game_scene_node );
			geometry.count=std::clamp( tgt.hit.record->bone_count, 0, int( geometry.bones.size() ) );
			std::copy_n( tgt.hit.record->bones, geometry.count, geometry.bones.begin() );
			geometry.valid=geometry.count>0 && geometry.hitboxes.count>0;

			features::misc::g_shot_logs.stage( cmd->number, tgt.hit.pawn, tgt.hit.hitgroup, geometry );
		}

		math::vector3 current_viewangles = velocity::game::visual_camera.angles;
		if ( base && base->has_viewangles( ) )
		{
			const auto* va = base->viewangles( );
			current_viewangles = { va->x( ), va->y( ), va->z( ) };
		}

		const auto command_aim=emitted->base;
		rotate_movement(cmd,current_viewangles,command_aim);

		// The shot history retains the real aim while hide-on-shot changes the base pose.
		if ( base )
		{
			auto* angles = base->mutable_viewangles( );
			angles->set_x( command_aim.x );
			angles->set_y( command_aim.y );
			angles->set_z( command_aim.z );
		}
		if ( settings::g_esp.m_player.m_chams.onshot.enabled.value )
		{
			const auto& record = *tgt.hit.record;
			auto& pose=m_pending_onshot.emplace(pending_onshot{});
			pose.pawn=tgt.hit.pawn; pose.handle=record.pawn_handle; pose.command=cmd->number;
			pose.count=std::clamp(record.bone_count,0,int(pose.bones.size()));
			std::copy_n(record.bones,pose.count,pose.bones.begin());
		}
		return true;
	}

	void rage::fire_melee( velocity::game::native_command* cmd, const target& tgt, const velocity::game::local_player& local )
	{
		if ( !cmd || !tgt.hit.record || !tgt.hit.record->valid )
		{
			return;
		}

		const auto live_entities=velocity::game::runtime_entities();
		const auto live_target=live_entities ? live_entities->by_handle(tgt.hit.record->pawn_handle) : std::nullopt;
		const auto live_shooter=live_entities ? live_entities->by_handle(local.pawn_handle) : std::nullopt;
		if (!live_target || !live_shooter || !tgt.hit.record->current_pose ||
			validate_shot_target(live_target->object,tgt.hit.pawn,tgt.hit.record->game_scene_node,
				combat_offset({"C_BaseEntity","m_iHealth"}),combat_offset({"C_BaseEntity","m_pGameSceneNode"}))!=shot_target_status::valid) return;
		const auto eye=tgt.hit.source_eye.position;
		if (!finite_vector(eye) || !finite_vector(tgt.hit.aim_angle)) return;
		math::vector3 direction{};
		math::helpers::angle_vectors_left(tgt.hit.aim_angle,&direction);
		const auto& state=g_shared.ctx();
		if (state.weapon_type==cstypes::weapon_type::taser) {
			if (trace_taser_hit(eye,direction,state.range,live_target->object,live_shooter->object).hit_entity!=live_target->object) return;
		} else {
			const auto info=get_knife_info(local);
			if ((tgt.hit.attack_type==1 && !info.can_stab) || (tgt.hit.attack_type!=1 && !info.can_slash)) return;
			if (trace_knife_hit(eye,direction,tgt.hit.attack_type==1 ? 50.f : 66.f,live_target->object,live_shooter->object).hit_entity!=live_target->object) return;
		}
		if ( !velocity::game::prepare_command_history( *cmd ) ) return;
		this->m_firing_this_tick = true;

		auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
		const auto entities = velocity::game::runtime_entities( );
		const auto ctrl_rec = entities ? entities->by_handle( local.controller_handle ) : std::nullopt;
		const auto local_controller = ctrl_rec ? ctrl_rec->object : 0;

		const auto tick_base = local_controller
			? memory::safe_read<int>( local_controller + combat_offset( { "CBasePlayerController", "m_nTickBase" } ) ).value_or( 0 )
			: 0;
		m_pending_shot_tick=tick_base;
		m_pending_shot_time=g_shared.ctx().current_time;
		m_pending_melee=true;
		m_decision=shot_decision::proposed;

		const auto is_secondary = tgt.hit.attack_type == 1;
		const auto attack_button = is_secondary
			? cstypes::command_buttons::in_second_attack
			: cstypes::command_buttons::in_attack;

		m_pending_attack=attack_button;
		cmd->buttons.value |= attack_button;
		cmd->buttons.changed |= attack_button;
		cmd->buttons.scroll &= ~attack_button;

		const auto history_size = cmd->message.input_history_size( );
		const auto history_index = history_size - 1;
		if ( history_size > 0 )
		{
			if ( is_secondary ) cmd->message.set_attack2_start_history_index( history_index );
			else cmd->message.set_attack1_start_history_index( history_index );
		}

		if (auto* entry=history_index>=0 ? cmd->message.mutable_input_history(history_index) : nullptr) {
			if (auto* angles=entry->mutable_view_angles()) {
				angles->set_x(tgt.hit.aim_angle.x); angles->set_y(tgt.hit.aim_angle.y); angles->set_z(0.f);
			}
		}

		if ( base )
		{
			auto* angles = base->mutable_viewangles( );
			angles->set_x( tgt.hit.aim_angle.x );
			angles->set_y( tgt.hit.aim_angle.y );
			angles->set_z(0.f);
		}
	}

	std::vector<math::vector3> rage::generate_multipoints( const velocity::game::hitbox_entry& hitbox, const math::vector3& center, const math::quaternion& bone_rot, float pointscale, const math::vector3& shoot_pos, float inaccuracy ) const
	{
		const auto& weapon = g_shared.ctx();
		const auto& config = settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const bool dynamic_scale = config.dynamic_pointscale.value && !(config.nospread_enabled() && weapon.num_bullets == 1);
		return hitbox_multipoints(hitbox, center, bone_rot, pointscale, shoot_pos, inaccuracy,
			weapon.spread, dynamic_scale);
	}

	bool rage::should_stop_movement( const aim_context& ctx ) const
	{
		const auto& shared_ctx = g_shared.ctx( );
		const auto& cfg_group = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );
		const auto speed_2d = ctx.velocity.length_2d( );
		if ( !std::isfinite( speed_2d ) ) return false;

		if ( ctx.on_ground )
		{
			const bool slide = cfg_group.autostop_slide.value &&
				!( shared_ctx.weapon_type == cstypes::weapon_type::sniper && ctx.is_scoped );
			const float target_speed = slide ? ( ctx.weapon_max_speed * ( 0.34f * 0.99f ) ) : 0.f;
			return speed_2d > target_speed + 0.5f;
		}

		if ( !cfg_group.autostop_air.value || speed_2d <= 0.9f )
		{
			return false;
		}
		return true;
	}

	float rage::get_min_damage( const settings::combat::ragebot::weapon_group& config, int target_health, bool override_active ) const
	{
		if ( override_active )
		{
			return static_cast<float>( config.min_damage_override_value );
		}

		const auto base = static_cast<float>( config.min_damage );
		const auto hp = static_cast<float>( target_health );
		if ( hp < base )
		{
			return hp + 1.0f;
		}

		return base;
	}

	float rage::get_knife_damage( float raw, int armor, float armor_ratio ) const
	{
		if ( armor <= 0 )
		{
			return raw;
		}

		const auto ratio = armor_ratio * 0.5f;
		auto damage_to_health = raw * ratio;
		const auto damage_to_armor = ( raw - damage_to_health ) * 0.5f;

		if ( damage_to_armor > static_cast<float>( armor ) )
		{
			damage_to_health = raw - static_cast<float>( armor ) * 2.0f;
		}

		return std::max( 0.0f, std::floorf( damage_to_health ) );
	}

	velocity::game::trace_result rage::trace_taser_hit( const math::vector3& origin, const math::vector3& forward, float range, std::uintptr_t target_pawn, std::uintptr_t local_pawn ) const
	{
		const auto end = origin + forward * range;
		auto line_res = velocity::game::trace_line( origin, end, local_pawn, 0x001c1003, 4 );
		if ( line_res && ( line_res->fraction < 1.0f || line_res->all_solid ) && line_res->hit_entity == target_pawn )
		{
			return *line_res;
		}

		for ( auto radius = 2.0f; radius <= 4.0f; radius += 2.0f )
		{
			const auto sweep_end = end - forward * radius;
			const math::vector3 mins{ -radius, -radius, -radius };
			const math::vector3 maxs{ radius, radius, radius };
			auto hull_res = velocity::game::trace_hull( origin, sweep_end, mins, maxs, local_pawn, 0x001c1003, 4 );
			if ( hull_res && ( hull_res->fraction < 1.0f || hull_res->all_solid ) && hull_res->hit_entity == target_pawn )
			{
				return *hull_res;
			}
		}

		velocity::game::trace_result miss{ };
		miss.fraction = 1.0f;
		miss.hit_entity = 0;
		return miss;
	}

	velocity::game::trace_result rage::trace_knife_hit( const math::vector3& origin, const math::vector3& forward, float reach, std::uintptr_t target_pawn, std::uintptr_t local_pawn ) const
	{
		const auto end = origin + forward * reach;
		auto line_res = velocity::game::trace_line( origin, end, local_pawn, 0x0c3001, 4 );
		if ( line_res && ( line_res->fraction < 1.0f || line_res->all_solid ) && line_res->hit_entity == target_pawn )
		{
			return *line_res;
		}

		for ( auto radius = 14.0f; radius > 0.0f; radius -= 3.0f )
		{
			const auto sweep_end = end - forward * radius;
			const math::vector3 mins{ -radius, -radius, -radius };
			const math::vector3 maxs{ radius, radius, radius };
			auto hull_res = velocity::game::trace_hull( origin, sweep_end, mins, maxs, local_pawn, 0x0c3001, 4 );
			if ( hull_res && ( hull_res->fraction < 1.0f || hull_res->all_solid ) && hull_res->hit_entity == target_pawn )
			{
				return *hull_res;
			}
		}

		velocity::game::trace_result miss{ };
		miss.fraction = 1.0f;
		miss.hit_entity = 0;
		return miss;
	}

	void rage::update_penetration_crosshair( const velocity::game::local_player& local )
	{
		const auto& cfg = settings::g_combat.m_penetration_crosshair;
		const auto& ctx = g_shared.ctx( );

		if ( !cfg.enabled.value || !ctx.valid || !local.alive( ) || local.team < 2 || !ctx.weapon ||
			 ctx.weapon_type < cstypes::weapon_type::pistol || ctx.weapon_type > cstypes::weapon_type::lmg )
		{
			this->m_penetration_crosshair_state.store( penetration_crosshair_state::unavailable, std::memory_order_relaxed );
			return;
		}

		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;
		if ( !local_pawn )
		{
			this->m_penetration_crosshair_state.store( penetration_crosshair_state::unavailable, std::memory_order_relaxed );
			return;
		}

		const auto eye_pos = g_shared.get_eye_position( local_pawn );
		auto view_angles = velocity::game::visual_camera.angles;
		const auto aim_punch = g_shared.get_aim_punch( local_pawn );
		view_angles.x += aim_punch.x;
		view_angles.y += aim_punch.y;

		math::vector3 forward{ };
		math::helpers::angle_vectors_left( view_angles, &forward );

		auto pen_damage{ 0.0f };
		const auto can_pen = g_shared.pen( ).can( eye_pos, forward, pen_damage, local );
		if ( const auto trace = velocity::game::trace_line( eye_pos, eye_pos + forward * 4096.0f, local_pawn );
			 trace && trace->fraction < 0.999f && trace->normal.length_sqr( ) > 0.25f )
		{
			const auto n = trace->normal.normalized( );
			const float d = trace->end.dot( n );
			const float dist = ( trace->end - eye_pos ).length( );
			this->m_pen_nx.store( n.x, std::memory_order_relaxed );
			this->m_pen_ny.store( n.y, std::memory_order_relaxed );
			this->m_pen_nz.store( n.z, std::memory_order_relaxed );
			this->m_pen_plane_d.store( d, std::memory_order_relaxed );
			this->m_pen_dist.store( dist, std::memory_order_relaxed );
			this->m_pen_has_surface.store( true, std::memory_order_release );
		}
		else
		{
			this->m_pen_has_surface.store( false, std::memory_order_release );
		}
		this->m_penetration_crosshair_state.store(
			can_pen ? penetration_crosshair_state::penetrable : penetration_crosshair_state::blocked,
			std::memory_order_relaxed
		);
	}

} // namespace features::combat
