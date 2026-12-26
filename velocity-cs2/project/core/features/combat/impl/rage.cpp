#include <core/features/combat/movement_prediction.hpp>
#include <core/features/combat/aim_refinement.hpp>
#include <core/features/combat/antiaim_logic.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/shot_target.hpp>
#include <core/features/combat/pose_equivalence.hpp>
#include <core/features/combat/record_selection.hpp>
#include <core/features/combat/history_timing.hpp>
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
#if defined(VELOCITY_DEVELOPMENT)
		static auto next_diagnostic=std::chrono::steady_clock::time_point{};
		const auto now=std::chrono::steady_clock::now();
		if (cmd && now>=next_diagnostic) {
			next_diagnostic=now+std::chrono::seconds(1);
			velocity::debug::log("[rage] command=%d weapon=%u decision=%s unavailable=%d",cmd->number,
				unsigned(g_shared.ctx().item_def_idx),shot_decision_name(m_decision),m_unavailable_samples);
		}
#endif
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
			m_decision=shot_decision::committed;
		} else {
			m_firing_this_tick=false;
			m_zeus_fired=false;
			m_duckpeek_reduck=false;
			m_decision=shot_decision::rejected;
		}
	}

	void rage::run_command( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage )
	{
		m_decision=shot_decision::idle;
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
		const auto speed = local.velocity.length_2d( );
		if ( !ctx.on_ground )
		{
			const auto& cfg_group = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );
			if ( !cfg_group.autostop_air.value || speed <= 4.0f )
			{
				return std::nullopt;
			}
			const auto& cv = velocity::game::latest_convars( );
			const auto sv_gravity = cv.gravity.value_or( 800.0f );
			const auto air_accel = cv.air_acceleration.value_or( 12.0f );
			const auto entities = velocity::game::runtime_entities( );
			const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
			const auto local_pawn = pawn_rec ? pawn_rec->object : 0;
			const auto movement_services = local_pawn
				? memory::safe_read<std::uintptr_t>( local_pawn + combat_offset( { "C_BasePlayerPawn", "m_pMovementServices" } ) ).value_or( 0 )
				: 0;
			const auto prestate = systems::prediction::capture_prestate( local_pawn, movement_services );
			const auto surface_friction = ( prestate && std::isfinite( prestate->surface_friction ) && prestate->surface_friction > 0.05f )
				? prestate->surface_friction : 1.0f;
			const float decel_per_tick = std::max( shared_ctx.weapon_max_speed * air_accel * surface_friction * cstypes::tick_interval, 15.0f );
			const int stop_ticks = std::clamp( static_cast<int>( std::ceil( speed / decel_per_tick ) ), 1, 10 );

			auto sim_vel = local.velocity;
			auto sim_eye = current_eye;
			for ( int i = 0; i < stop_ticks; ++i )
			{
				const float s = sim_vel.length_2d( );
				if ( s > 0.001f )
				{
					const float ns = std::max( s - decel_per_tick, 0.0f );
					sim_vel.x *= ( ns / s );
					sim_vel.y *= ( ns / s );
				}
				sim_vel.z -= sv_gravity * cstypes::tick_interval;
				sim_eye += sim_vel * cstypes::tick_interval;
			}
			// Native inaccuracy already includes airborne error (dump 0x145ca0).
			// Predict it once using the complete velocity, including vertical speed.
			const float future_inac = g_shared.get_inaccuracy_at_velocity( local_pawn, sim_vel );
			if (!std::isfinite(future_inac) || future_inac<0.f) return std::nullopt;
			return stop_prediction{ .eye = sim_eye, .inaccuracy = future_inac };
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
		const float target=slide ? ctx.weapon_max_speed*.32f : 0.f;
		if (speed <= target+1.f) return {};
		auto velocity=pre->networked_velocity; velocity.z=0.f;
		auto origin=pre->origin;
		const auto hull=(pre->flags & 2u) ? hulls->ducked : hulls->standing;
		for (int tick=0; tick<15; ++tick) {
			const float current_speed=velocity.length_2d();
			const auto brake=predict_brake(current_speed,target,ctx.weapon_max_speed,*cv.friction,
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
				? g_shared.lc( ).extrapolate( pawn ) : std::nullopt;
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

	void rage::run_gun( velocity::game::native_command* cmd, const aim_context& ctx, const velocity::game::local_player& local, bool allow_fire )
	{
		if ( !settings::g_combat.m_ragebot.enabled.value ) { m_fire_delay.reset(); return; }
		const auto weapon = g_shared.ctx();
		const auto& config = settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const float required = std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value, 0, 100) / 100.f;
		auto candidates = gather_candidates(local);
		if ( candidates.empty() ) { m_fire_delay.reset(); m_decision=m_unavailable_samples ? shot_decision::unavailable : shot_decision::no_target; return; }
		auto eyes = g_shared.sh().get_candidates();
		if ( eyes.count == 0 ) { eyes.entries[0].position=g_shared.get_shoot_position(); eyes.entries[0].is_uninterpolated=true; eyes.count=1; }
		const auto scan = [&](const math::vector3& offset, float inaccuracy) {
			std::vector<scan_hit> hits;
			for ( int i=0; i<eyes.count; ++i ) {
				const auto eye = eyes.entries[i].position + offset;
				if ( !finite_vector(eye) ) continue;
				auto found = scan_players(eye, inaccuracy, ctx, candidates, local);
				for ( auto& hit : found ) { hit.source_eye=eyes.entries[i]; hit.source_eye.position=eye; hits.push_back(std::move(hit)); }
			}
			return rank_targets(ctx, hits, inaccuracy);
		};
		const auto& groups = settings::g_combat.m_ragebot.groups;
		const auto group_index = &config - groups.data();
		const bool bound = (m_force_shot_binds.load(std::memory_order_relaxed) & (std::uint32_t{1} << group_index)) != 0;
		const bool force_enabled = ctx.on_ground ? bound : config.force_shot_air.value || (bound && ctx.velocity.length_2d() <= .1f);
		const bool force = force_enabled && g_shared.is_max_accuracy(ctx.predicted_inaccuracy);
		auto ranked = scan({}, ctx.predicted_inaccuracy);
		if ( ranked.empty() ) { m_fire_delay.reset(); m_decision=m_unavailable_samples ? shot_decision::unavailable : shot_decision::no_target; return; }
		if ( allow_fire && cmd && settings::g_combat.m_autos.scope.value &&
			weapon.weapon_type == cstypes::weapon_type::sniper && !weapon.is_scoped && !config.no_spread.value ) {
			const auto now=std::chrono::steady_clock::now();
			if ( m_scope_weapon != weapon.weapon ) { m_scope_weapon=weapon.weapon; m_next_scope={}; }
			if ( now >= m_next_scope && !(cmd->buttons.value & cstypes::command_buttons::in_second_attack) ) {
				cmd->buttons.value |= cstypes::command_buttons::in_second_attack;
				cmd->buttons.changed |= cstypes::command_buttons::in_second_attack;
				cmd->buttons.scroll &= ~cstypes::command_buttons::in_second_attack;
				m_next_scope=now+std::chrono::milliseconds(500);
			}
			m_decision=shot_decision::scoping;
			return;
		}
		const bool duckpeek=settings::g_combat.m_duckpeek.enabled.value && ctx.on_ground;
		if ( duckpeek && !m_duckpeek_reduck ) {
			const float inaccuracy=get_standing_inaccuracy(local,ctx);
			auto standing=scan({0.f,0.f,ctx.standing_eye_delta},inaccuracy);
			const auto planned=refine_best(standing,inaccuracy,ctx.spread,false);
			m_release_duck_for_shot=planned.valid && planned.hitchance >= required;
		}
		bool point_refined=false;
		while ( !ranked.empty() ) {
			auto best=refine_best(ranked,ctx.predicted_inaccuracy,ctx.spread,force);
			if (!point_refined && !ranked.empty() && allow_fire && cmd && config.dynamic_pointscale.value &&
				config.pointscale>0.f && !config.no_spread.value) {
				point_refined=true;
				const auto adjusted=refine_aim_point(best.valid ? best : ranked.front(),ctx,ctx.predicted_inaccuracy,ctx.spread);
				if (adjusted.valid && (adjusted.rank.passes || force)) best=adjusted;
			}
			if ( !best.valid ) break;
			m_revolver_target_viable=true;
			if ( duckpeek && m_duckpeek_reduck ) break;
			if ( fire_gun(cmd,best,force,best.hit.source_eye.position,local,allow_fire) ) {
				if ( duckpeek && m_firing_this_tick ) { m_duckpeek_reduck=true; m_release_duck_for_shot=false; }
				return;
			}
			// Reject only this plan. Other records/points may still be shootable.
			ranked.erase(ranked.begin());
		}
		m_decision=m_unavailable_samples ? shot_decision::unavailable : shot_decision::inaccurate;
		if ( config.autostop.value && should_stop_movement(ctx) ) {
			if ( const auto stop=predict_stop(ctx,eyes.entries[0].position,local) ) {
				const auto offset=config.autostop_early.value ? stop->eye-eyes.entries[0].position : math::vector3{};
				auto stopped=scan(offset,stop->inaccuracy);
				const auto planned=refine_best(stopped,stop->inaccuracy,ctx.spread,false);
				m_should_stop=planned.valid && planned.hitchance >= required;
				if ( m_should_stop ) m_decision=shot_decision::stopping;
			}
		}
		m_fire_delay.reset();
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
			eye_candidates.entries[ 0 ].is_uninterpolated = true;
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
			eye_candidates.entries[ 0 ].is_uninterpolated = true;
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

	std::vector<rage::scan_hit> rage::scan_players( const math::vector3& eye, float inaccuracy, const aim_context& ctx, std::vector<candidate>& candidates, const velocity::game::local_player& local ) const
	{
		std::vector<std::vector<scan_hit>> per_candidate( candidates.size( ) );

		for ( std::size_t ci = 0; ci < candidates.size( ); ++ci )
		{
			auto& cand = candidates[ ci ];
			auto& candidate_hits = per_candidate[ ci ];
			candidate_hits.reserve( 24 );
			struct prior_scan { const shared::lagcomp::record* record; std::size_t begin, count; int record_index; };
			std::array<prior_scan, k_max_scan_records> scanned{};
			int scanned_count = 0;

			for ( auto ri = 0; ri < cand.record_count; ++ri )
			{
				if ( !cand.records[ ri ] || !cand.records[ ri ]->valid )
				{
					continue;
				}
				const auto* record = cand.records[ri];
				const prior_scan* equivalent = nullptr;
				for ( int i = 0; i < scanned_count; ++i )
				{
					const auto* previous = scanned[i].record;
					if ( record->current_pose && !previous->current_pose ) continue;
					const auto& context = cand.penetration_contexts[scanned[i].record_index];
					if ( context && same_hitbox_pose( record->game_scene_node, record->bones, record->bone_count,
						previous->game_scene_node, previous->bones, previous->bone_count, context->hitboxes ) )
					{ equivalent = &scanned[i]; break; }
				}
				if ( equivalent )
				{
					// Identical hitbox poses have identical traces from this eye. Preserve
					// each record in the results so normal tick selection still applies.
					const auto begin = equivalent->begin, count = equivalent->count;
					const auto first = candidate_hits.size();
					auto context = std::make_shared<shared::penetration::run_context>(*cand.penetration_contexts[equivalent->record_index]);
					context->record = cand.records[ri];
					cand.penetration_contexts[ri] = context;
					append_reused_record_hits( candidate_hits, begin, count, cand.records[ri] );
					for ( auto i=first; i<candidate_hits.size(); ++i ) candidate_hits[i].penetration_context=context;
					continue;
				}

				auto hits = this->scan_player( eye, inaccuracy, ctx, cand, cand.records[ ri ], local );

				scanned[scanned_count++] = { record, candidate_hits.size(), hits.size(), ri };
				for ( auto& h : hits )
				{
					candidate_hits.push_back( std::move( h ) );
				}

			}
		}

		std::vector<scan_hit> flat;
		auto total_hits{ std::size_t{ } };
		for ( const auto& hits : per_candidate )
		{
			total_hits += hits.size( );
		}
		flat.reserve( total_hits );

		for ( auto& v : per_candidate )
		{
			for ( auto& h : v )
			{
				flat.push_back( std::move( h ) );
			}
		}

		return flat;
	}

	std::vector<rage::scan_hit> rage::scan_player( const math::vector3& eye, float inaccuracy, const aim_context& ctx, candidate& cand, shared::lagcomp::record* record, const velocity::game::local_player& local ) const
	{
		if ( !cand.pawn || cand.record_count <= 0 || cand.health <= 0 )
		{
			return { };
		}

		const auto& shared_ctx = g_shared.ctx( );
		const auto& config = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );

		int record_index = -1;
		for ( int i = 0; i < cand.record_count; ++i ) if ( cand.records[i] == record ) { record_index = i; break; }
		if ( record_index < 0 ) return {};
		auto& cached_context = cand.penetration_contexts[ record_index ];
		if ( !cached_context )
		{
			cached_context=std::make_shared<shared::penetration::run_context>(g_shared.pen().prepare_target(cand.pawn,record));
			cached_context->require_native_penetration=true;
			cached_context->native_trace=velocity::game::prepare_native_bullet_context();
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
			int bone_index;
			velocity::game::hitbox_entry hitbox;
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
			cp.bone_index = hb->bone;
			cp.hitbox = *hb;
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
					tp.bone_index = hb->bone;
					tp.hitbox = *hb;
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

		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;

		constexpr std::uint64_t trace_mask = 0x1c3003;
		constexpr std::uint8_t trace_layer = 4;
		velocity::game::trace_line_batch line_batch;
		const bool batch_ready = pen_ctx.native_trace &&
			velocity::game::prepare_trace_line_batch( line_batch, pen_ctx.native_trace->backend, local_pawn, trace_mask, trace_layer );
		auto* batch = batch_ready ? &line_batch : nullptr;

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
			shared::penetration::result pen{};
			if ( !g_shared.pen( ).run( eye, tp.position, pen_ctx, local_pawn, local.team, pen, trace_mask, trace_layer, cand.min_damage / std::clamp(shared_ctx.num_bullets, 1, 32), hitgroup, batch ) )
			{
				continue;
			}

			if ( pen.damage * std::clamp(shared_ctx.num_bullets, 1, 32) < cand.min_damage )
			{
				continue;
			}
			// fire_gun cannot validate a wallbang against a historical or predicted
			// collision pose. Do not let such a point suppress a shootable target.
			if ( !record_passes_penetration_gate( pen.penetrated, record->current_pose ) )
			{
				continue;
			}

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
		float inaccuracy, float spread, bool trace_world, std::optional<int> fixed_seed ) const
	{
		if ( !hit.record || !hit.record->valid || !hit.penetration_context ||
			!finite_vector(hit.source_eye.position) || !finite_vector(angles) ) return {};
		const auto weapon = g_shared.ctx();
		if ( !weapon.valid || weapon.num_bullets < 1 || weapon.num_bullets > 32 ||
			!std::isfinite(weapon.range) || weapon.range <= 0.f ) return {};
		const auto local = velocity::game::latest_local_player();
		const auto entities = velocity::game::runtime_entities();
		const auto shooter = local && entities ? entities->by_handle(local->pawn_handle) : std::nullopt;
		if ( !local || !shooter ) return {};
		const auto mode=memory::safe_read<int>(weapon.weapon+combat_offset({"C_CSWeaponBase","m_weaponMode"}));
		if (!mode || *mode<0 || *mode>1) return {};
		const auto& context = *hit.penetration_context;
		const auto& config = settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const bool ideal = velocity::game::latest_convars().weapon_accuracy_nospread.value_or(false) ||
			( config.no_spread.value && !fixed_seed );
		const int samples = ideal || fixed_seed ? 1 : 256;
		math::vector3 forward{}, left{}, up{};
		math::helpers::angle_vectors_left(angles, &forward, &left, &up);
		velocity::game::trace_line_batch batch;
		const bool batched = trace_world && context.native_trace && velocity::game::prepare_trace_line_batch(
			batch, context.native_trace->backend, shooter->object, 0x1c3003, 4);
		return evaluate_shot(samples, hit.minimum_damage,
			[&](int sample) -> std::optional<velocity::game::spread_pattern> {
				if ( ideal ) { velocity::game::spread_pattern zero; zero.count = weapon.num_bullets; return zero; }
				return g_shared.calculate_pattern(fixed_seed.value_or(sample), inaccuracy, spread,
					weapon.recoil_index, weapon.item_def_idx, weapon.num_bullets, *mode);
			},
			[&](int, int, const math::vector2& offset) -> std::optional<float> {
				const auto direction = (forward + left*offset.x + up*offset.y).normalized();
				if ( !finite_vector(direction) ) return {};
				const auto result = g_shared.pen().evaluate(hit.source_eye.position,
					hit.source_eye.position + direction*weapon.range, context, shooter->object, local->team,
					0x1c3003, 4, 0.f, -1, batched ? &batch : nullptr, trace_world);
				return result ? std::optional{result->damage} : std::nullopt;
			});
	}

	std::vector<rage::target> rage::rank_targets( const aim_context& ctx, const std::vector<scan_hit>& hits, float inaccuracy ) const
	{
		std::vector<target> ranked;
		ranked.reserve(hits.size());
		const auto& config = settings::g_combat.m_ragebot.get_group(g_shared.ctx().weapon_type);
		const float required = std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value, 0, 100) / 100.f;
		for ( const auto& hit : hits ) {
			if ( !hit.record || !hit.record->valid || (!hit.record->extrapolated && !hit.record->is_valid()) ) continue;
			const auto estimate = assess_shot(hit, hit.aim_angle, inaccuracy, ctx.spread, false);
			if ( !estimate ) { ++m_unavailable_samples; continue; }
			target choice;
			choice.hit = hit;
			choice.weapon = g_shared.ctx().weapon;
			choice.hitchance = estimate->chance;
			choice.rank = {estimate->chance >= required, !hit.record->extrapolated,
				estimate->expected_damage >= hit.health, hit.is_center, !hit.penetrated,
				estimate->chance, std::min(estimate->expected_damage, float(hit.health)), hit.fov, hit.record->tick};
			choice.valid = choice.rank.valid();
			if ( choice.valid ) ranked.push_back(std::move(choice));
		}
		std::stable_sort(ranked.begin(), ranked.end(), [](const target& a, const target& b) { return better_shot(a.rank,b.rank); });
		return ranked;
	}

	rage::target rage::refine_best( std::vector<target>& ranked, float inaccuracy, float spread, bool force ) const
	{
		const auto& config=settings::g_combat.m_ragebot.get_group(g_shared.ctx().weapon_type);
		const float required=std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value,0,100)/100.f;
		const auto found=refine_shots(ranked,force,
			[&](const target& choice) { auto result=assess_shot(choice.hit,choice.hit.aim_angle,inaccuracy,spread,true); if (!result) ++m_unavailable_samples; return result; },
			[&](target& choice,const shot_probability& result) {
				choice.hitchance=result.chance;
				choice.rank.chance=result.chance;
				choice.rank.passes=result.chance>=required;
				choice.rank.lethal=result.expected_damage>=choice.hit.health;
				choice.rank.expected_damage=std::min(result.expected_damage,float(choice.hit.health));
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
			(original.evaluation && original.hitchance>=1.f && original.rank.lethal)) return original;
		const auto& weapon=g_shared.ctx();
		if (!weapon.valid || weapon.num_bullets!=1) return original;
		const auto local=velocity::game::latest_local_player();
		const auto entities=velocity::game::runtime_entities();
		const auto shooter=local && entities ? entities->by_handle(local->pawn_handle) : std::nullopt;
		if (!shooter) return original;
		const auto& config=settings::g_combat.m_ragebot.get_group(weapon.weapon_type);
		const auto& context=*original.hit.penetration_context;
		if (context.geometry_count<1 || context.geometry_count>int(context.geometry.size())) return original;
		const auto eye=original.hit.source_eye.position;
		math::vector3 forward{},left{},up{};
		math::helpers::angle_vectors_left(original.hit.aim_angle,&forward,&left,&up);
		const auto cone=inaccuracy+spread;
		if (!std::isfinite(cone) || cone<=0.f) return original;
		aim_ray_centroid centroid;
		velocity::game::trace_line_batch batch;
		const bool batched=context.native_trace && velocity::game::prepare_trace_line_batch(
			batch,context.native_trace->backend,shooter->object,0x1c3003,4);
		for (const auto& sample:refinement_disk()) {
			const auto direction=(forward+left*(sample.x*cone)+up*(sample.y*cone)).normalized();
			const auto result=g_shared.pen().evaluate(eye,eye+direction*weapon.range,context,shooter->object,local->team,
				0x1c3003,4,0.f,-1,batched ? &batch : nullptr,true);
			if (!result || !centroid.add(direction,result->damage,float(original.hit.health))) return original;
		}
		const auto point=centroid.project(eye,original.hit.position);
		if (!point || (*point-original.hit.position).length_sqr()<.0001f) return original;
		auto adjusted=original;
		adjusted.hit.position=*point;
		adjusted.hit.aim_angle=math::helpers::calculate_angle(eye,*point);
		adjusted.hit.fov=math::helpers::angle_distance(ctx.view_angles,adjusted.hit.aim_angle);
		if (!std::isfinite(adjusted.hit.fov) || adjusted.hit.fov>config.max_fov) return original;
		// Keep the new ray in the configured core of the originally selected
		// hitbox; a weighted cloud must not silently expand pointscale.
		const auto shape=std::find_if(context.geometry.begin(),context.geometry.begin()+context.geometry_count,
			[&](const auto& item){return item.index==original.hit.hitbox_index;});
		if (shape==context.geometry.begin()+context.geometry_count) return original;
		auto core=*shape;
		const float scale=std::clamp(config.pointscale/100.f,0.f,.98f);
		const auto center=(core.start+core.end)*.5f;
		core.start=center+(core.start-center)*scale; core.end=center+(core.end-center)*scale; core.radius*=scale;
		const auto middle=(core.mins+core.maxs)*.5f;
		core.mins=middle+(core.mins-middle)*scale; core.maxs=middle+(core.maxs-middle)*scale;
		math::vector3 direction{};
		math::helpers::angle_vectors_left(adjusted.hit.aim_angle,&direction);
		float fraction=1.f;
		if (!core.intersect(eye,direction*weapon.range,fraction)) return original;
		const auto center_hit=g_shared.pen().evaluate(eye,eye+direction*weapon.range,context,shooter->object,local->team,
			0x1c3003,4,0.f,-1,batched ? &batch : nullptr,true);
		if (!center_hit || center_hit->hitbox!=original.hit.hitbox_index || center_hit->damage<original.hit.minimum_damage) return original;
		const auto estimate=assess_shot(adjusted.hit,adjusted.hit.aim_angle,inaccuracy,spread,true);
		if (!estimate) return original;
		if (original.evaluation && estimate->chance<original.hitchance) return original;
		const float required=std::clamp(config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value,0,100)/100.f;
		adjusted.evaluation=*estimate; adjusted.hitchance=estimate->chance;
		adjusted.hit.damage=center_hit->damage; adjusted.hit.penetrated=center_hit->penetrated; adjusted.hit.is_center=false;
		adjusted.rank.passes=estimate->chance>=required; adjusted.rank.chance=estimate->chance;
		adjusted.rank.expected_damage=std::min(estimate->expected_damage,float(original.hit.health));
		adjusted.rank.lethal=estimate->expected_damage>=original.hit.health;
		adjusted.rank.direct=!center_hit->penetrated; adjusted.rank.center=false; adjusted.rank.fov=adjusted.hit.fov;
		return better_shot(adjusted.rank,original.rank) ? adjusted : original;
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

	bool rage::fire_gun( velocity::game::native_command* cmd, const target& tgt, bool force_available, const math::vector3& shoot_eye, const velocity::game::local_player& local, bool allow_fire )
	{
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
		// A shot made while moving can be simulated from a later position within
		// the command. Recheck the same target from a one-tick movement envelope;
		// this guards corner peeks where the trace is valid only at one endpoint.
		auto& weapon_state = g_shared.ctx( );
		weapon_state.inaccuracy = g_shared.get_inaccuracy( true );
		weapon_state.spread = g_shared.get_spread( );
		const auto live_recoil=memory::safe_read<float>(weapon_state.weapon+combat_offset({"C_CSWeaponBase","m_flRecoilIndex"}));
		if (!live_recoil || !std::isfinite(*live_recoil) || *live_recoil<0.f) return false;
		weapon_state.recoil_index=*live_recoil;
		if ( !std::isfinite( weapon_state.inaccuracy ) || weapon_state.inaccuracy < 0.f ||
			!std::isfinite( weapon_state.spread ) || weapon_state.spread < 0.f ) return false;
		const auto& shot_group = settings::g_combat.m_ragebot.get_group( weapon_state.weapon_type );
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
		if ( !entry ) return false;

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
		const bool rewrites_player_clock = rewind && !tgt.hit.source_eye.is_uninterpolated;
		int stamp_tick = entry->has_player_tick_count( ) ? entry->player_tick_count( ) : tick_base;
		float stamp_frac = entry->has_player_tick_fraction( ) ? entry->player_tick_fraction( ) : 0.f;
		if ( rewrites_player_clock )
		{
			const auto& source = tgt.hit.source_eye;
			const auto offset = cstypes::tick_fraction::from_value( source.player_frac + source.lerp_ticks_frac );
			stamp_tick = source.player_tick + source.lerp_ticks_int + offset.tick;
			stamp_frac = offset.frac;
		}

		const auto native_punch = velocity::game::native_shot_punch( local_pawn, stamp_tick, stamp_frac );
		if (!native_punch) { ++m_unavailable_samples; m_decision=shot_decision::unavailable; return false; }
		const auto shot_punch=*native_punch;
		auto aim_angle = config.no_spread.value ? math::helpers::calculate_angle( shoot_eye, tgt.hit.position ) : tgt.hit.aim_angle;
		if ( !std::isfinite( shot_punch.x ) || !std::isfinite( shot_punch.y ) )
		{
			return false;
		}

		auto final_inaccuracy=weapon_state.inaccuracy;
		if ( !config.no_spread.value ) {
			const auto flags=memory::safe_read<std::uint32_t>(local_pawn+combat_offset({"C_BaseEntity","m_fFlags"}));
			if ( !flags ) return false;
			if ( !(*flags & 1u) ) {
				const auto gravity=velocity::game::latest_convars().gravity;
				const auto velocity=memory::safe_read<math::vector3>(local_pawn+combat_offset({"C_BaseEntity","m_vecAbsVelocity"}));
				if ( !gravity || !velocity || !std::isfinite(*gravity) || *gravity<0.f ) return false;
				auto projected=*velocity; projected.z-=*gravity*cstypes::tick_interval;
				const auto estimate=g_shared.get_inaccuracy_at_velocity(local_pawn,projected);
				if ( !std::isfinite(estimate) || estimate<0.f ) return false;
				final_inaccuracy=std::max(final_inaccuracy,estimate);
			}
		}

		if ( config.no_spread.value )
		{
			const auto& shot_convars = velocity::game::latest_convars( );
			// Scanning can take long enough for the weapon state to change. Use
			// the latest available values when solving the outgoing shot.
			auto shot_inaccuracy = g_shared.get_inaccuracy( true );
			const auto shot_spread = g_shared.get_spread( );
			if ( !std::isfinite( shot_inaccuracy ) || !std::isfinite( shot_spread ) )
			{
				
				this->m_firing_this_tick = false;
				return false;
			}
			
			const auto local_flags = local_pawn ? memory::safe_read<std::uint32_t>( local_pawn + combat_offset( { "C_BaseEntity", "m_fFlags" } ) ) : std::nullopt;
			const auto velocity_now = local_pawn ? memory::safe_read<math::vector3>( local_pawn + combat_offset( { "C_BaseEntity", "m_vecAbsVelocity" } ) ) : std::nullopt;
			if ( local_flags && !( *local_flags & 1u ) && velocity_now && shot_convars.gravity && std::isfinite( *shot_convars.gravity ) && *shot_convars.gravity >= 0.f && *shot_convars.gravity <= 2000.f )
			{
				auto projected = *velocity_now;
				projected.z -= *shot_convars.gravity * cstypes::tick_interval;
				const auto projected_inaccuracy = g_shared.get_inaccuracy_at_velocity( local_pawn, projected );
				
				if ( std::isfinite( projected_inaccuracy ) && projected_inaccuracy >= 0.f ) shot_inaccuracy = projected_inaccuracy;
			}
			shared_ctx.inaccuracy = shot_inaccuracy;
			final_inaccuracy = shot_inaccuracy;
			shared_ctx.spread = shot_spread;

			const auto corrected = g_shared.find_spread_correction( aim_angle, stamp_tick );
			if ( !corrected )
			{
				
				this->m_firing_this_tick = false;
				return false;
			}
			aim_angle = *corrected;
			velocity::game::record_spread_diagnostic( cmd->number, stamp_tick, local_pawn, shared_ctx.weapon, aim_angle, shot_punch, shoot_eye, tgt.hit.position, shared_ctx.item_def_idx, shared_ctx.inaccuracy, shared_ctx.spread, shared_ctx.recoil_index );
			
		}

		std::optional<int> fixed_seed;
		if ( config.no_spread.value ) {
			const auto seed=velocity::game::native_spread_seed(aim_angle,stamp_tick);
			if ( !seed ) return false;
			fixed_seed=static_cast<int>(*seed);
		}
		const auto verified=assess_shot(tgt.hit,aim_angle,final_inaccuracy,weapon_state.spread,true,fixed_seed);
		if ( !verified ) { m_decision=shot_decision::unavailable; return false; }
		const bool accurate=verified->chance >= required_percent/100.f;
		if ( !accurate && (config.no_spread.value || !force_available) ) return false;
		was_forced=!accurate;
		m_revolver_target_viable=true;
		const bool delay_ready=m_fire_delay.observe(tgt.hit.record->pawn_handle,weapon_state.weapon,
			settings::g_combat.m_ragebot.fire_delay_ms.value);
		m_revolver_shot_viable=delay_ready;
		if ( !allow_fire || !delay_ready ) { m_decision=shot_decision::delaying; return true; }

		this->m_firing_this_tick = true;
		m_pending_shot_tick=tick_base;
		m_pending_shot_time=shared_ctx.current_time;
		m_pending_melee=false;
		m_decision=shot_decision::proposed;

		const auto attack = this->m_revolver_secondary
			? cstypes::command_buttons::in_second_attack
			: cstypes::command_buttons::in_attack;

		{
			if ( auto* angles = entry->mutable_view_angles( ) )
			{
				angles->set_x( aim_angle.x - shot_punch.x );
				angles->set_y( aim_angle.y - shot_punch.y );
				angles->set_z( config.no_spread.value ? aim_angle.z : 0.f );
			}

			if ( rewind ) g_shared.apply_backtrack( cmd->message, *tgt.hit.record, shot_entities->handle_index( target_pawn->handle ) );

			if ( rewrites_player_clock )
			{
				entry->set_player_tick_count( stamp_tick );
				entry->set_player_tick_fraction( stamp_frac );
			}

			cmd->buttons.value |= attack;
			cmd->buttons.changed |= attack;
			// Physical mouse input uses scroll only for wheel events; it is not
			// part of a normal primary-fire edge.
			if ( this->m_revolver_secondary ) cmd->message.set_attack2_start_history_index( history_index );
			else cmd->message.set_attack1_start_history_index( history_index );
			features::misc::shot_geometry geometry;
			geometry.eye=shoot_eye; geometry.target=tgt.hit.position; geometry.velocity=tgt.hit.record->velocity; geometry.expected_hitbox=tgt.hit.hitbox_index;
			geometry.extrapolated=tgt.hit.record->extrapolated; geometry.backtrack=rewind; geometry.forced=was_forced;
			if ( !config.no_spread.value && shared_ctx.inaccuracy >= 0.f && shared_ctx.spread >= 0.f )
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

		auto punched_aim = aim_angle - shot_punch;
		punched_aim.z = config.no_spread.value ? aim_angle.z : 0.f;
		auto shot_pose = m_shot_pose;
		if ( !shot_pose && !settings::g_combat.m_antiaim.enabled.value )
			shot_pose = math::vector3{ 89.f, std::remainder( punched_aim.y + 180.f, 360.f ), 0.f };
		const auto command_aim = settings::g_combat.m_antiaim.hide_shots.value
			? antiaim_logic::hide_shot_angles( punched_aim, shot_pose,
				std::clamp( settings::g_combat.m_antiaim.hide_shots_mode.value, 0, 2 ) ) : punched_aim;
		rotate_movement( cmd, current_viewangles, command_aim );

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
			features::esp::player::pending_onshot_pose.publish( tgt.hit.pawn, record.pawn_handle, cmd->number,
				std::span( record.bones ), record.bone_count );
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
		std::vector<math::vector3> out;

		if (!std::isfinite(pointscale) || !std::isfinite(inaccuracy) || inaccuracy<0.f ||
			!finite_vector(center) || !finite_vector(shoot_pos)) return out;
		constexpr float max_safe_scale=.98f;
		auto scale=std::clamp(pointscale/100.f,0.f,max_safe_scale);
		if ( scale <= 0.01f )
		{
			return out;
		}

		const auto hb_mid = ( hitbox.mins + hitbox.maxs ) * 0.5f;
		const auto capsule_a = center + bone_rot.rotate_vector( hitbox.mins - hb_mid );
		const auto capsule_b = center + bone_rot.rotate_vector( hitbox.maxs - hb_mid );

		const float safe_radius=hitbox.radius>.001f ? hitbox.radius : 0.f;

		const auto& config = settings::g_combat.m_ragebot.get_group( g_shared.ctx( ).weapon_type );
		if ( config.dynamic_pointscale.value && safe_radius > 0.001f )
		{
			const auto cone = std::max( inaccuracy + g_shared.ctx( ).spread, 0.0f );
			const auto cone_radius = cone * ( center - shoot_pos ).length( );
			const auto automatic_scale = std::clamp( 1.f - cone_radius / safe_radius, 0.0f, max_safe_scale );
			scale = std::min( scale, automatic_scale );

			if ( scale <= 0.02f )
			{
				return out;
			}
		}

		const auto shoot_dir = ( center - shoot_pos ).normalized( );
		const auto ang = math::helpers::vector_to_angle( shoot_dir );

		math::vector3 left{ }, up{ };
		math::helpers::angle_vectors_left( ang, nullptr, &left, &up );
		const auto right = math::vector3{ -left.x, -left.y, -left.z };

		const auto surface_point = [ & ]( const math::vector3& direction ) -> math::vector3 {
			const auto dir = direction.normalized( );

			if ( safe_radius > 0.001f )
			{
				const auto reach = ( capsule_b - capsule_a ).length( ) + safe_radius * 2.0f + 1.0f;
				const auto origin = center + dir * reach;
				const auto delta = dir * ( reach * -2.0f );
				auto fraction{ 1.0f };

				if ( g_shared.ray_vs_capsule( origin, delta, capsule_a, capsule_b, safe_radius, fraction ) )
				{
					return origin + delta * fraction;
				}
			}
			else
			{
				auto inverse = bone_rot;
				inverse.x = -inverse.x;
				inverse.y = -inverse.y;
				inverse.z = -inverse.z;
				const auto local_dir = inverse.rotate_vector( dir );
				const auto extents = ( hitbox.maxs - hitbox.mins ) * 0.5f;
				auto distance = 8192.0f;

				if ( std::fabs( local_dir.x ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.x / local_dir.x ) );
				if ( std::fabs( local_dir.y ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.y / local_dir.y ) );
				if ( std::fabs( local_dir.z ) > 1.0e-6f ) distance = std::min( distance, std::fabs( extents.z / local_dir.z ) );

				if ( distance < 8192.0f )
				{
					return center + dir * distance;
				}
			}

			return center;
		};

		const auto scaled_point = [ & ]( const math::vector3& point, float s ) {
			return center + ( point - center ) * s;
		};
		const auto scaled_surface = [ & ]( const math::vector3& direction, float s ) {
			return scaled_point( surface_point( direction ), s );
		};

		switch ( hitbox.index )
		{
		case 0:
			out.reserve( 6 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			out.push_back( scaled_surface( up, scale * 0.92f ) );
			out.push_back( scaled_surface( -up, scale * 0.85f ) );
			if ( scale > 0.25f )
			{
				out.push_back( scaled_surface( ( up + right ).normalized( ), scale * 0.82f ) );
				out.push_back( scaled_surface( ( up - right ).normalized( ), scale * 0.82f ) );
			}
			break;
		case 2: case 3:
			out.reserve( 4 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			if ( scale > 0.48f )
			{
				// Safe inner ring: clears walls without grazing outer capsule edge
				out.push_back( scaled_surface( right, scale * 0.58f ) );
				out.push_back( scaled_surface( -right, scale * 0.58f ) );
			}
			break;
		case 4: case 5: case 6:
			out.reserve( 5 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			if ( scale > 0.48f )
			{
				out.push_back( scaled_surface( right, scale * 0.58f ) );
				out.push_back( scaled_surface( -right, scale * 0.58f ) );
			}
			if ( hitbox.index == 6 )
			{
				out.push_back( scaled_surface( up, scale * 0.85f ) );
			}
			break;
		case 7: case 8: case 9: case 10: case 11: case 12:
			out.reserve( 2 );
			out.push_back( scaled_point( capsule_a, scale ) );
			out.push_back( scaled_point( capsule_b, scale ) );
			break;
		case 13: case 14: case 15: case 16: case 17: case 18:
			out.reserve( 1 );
			out.push_back( scaled_point( capsule_b, scale ) );
			break;
		default:
			out.reserve( 2 );
			out.push_back( scaled_surface( right, scale ) );
			out.push_back( scaled_surface( -right, scale ) );
			break;
		}

		return out;
	}

	bool rage::should_stop_movement( const aim_context& ctx ) const
	{
		const auto& shared_ctx = g_shared.ctx( );
		const auto velocity = ctx.velocity;

		if ( shared_ctx.weapon_type == cstypes::weapon_type::sniper && !ctx.is_scoped )
		{
			if ( ctx.on_ground || ( !settings::g_combat.m_autos.scope.value && shared_ctx.item_def_idx != 40 ) )
			{
				return false;
			}
		}

		if ( ctx.on_ground )
		{
			const auto speed_2d = velocity.length_2d( );
			if ( speed_2d <= 0.1f )
			{
				return false;
			}

			const auto inaccuracy_move = memory::safe_read<float>(
				shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyMove" } ) ).value_or( 0.0f );
			const auto inaccuracy_stand = memory::safe_read<float>(
				shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyStand" } ) ).value_or( 0.0f );

			return speed_2d * inaccuracy_move > inaccuracy_stand;
		}

		const auto& cfg_group = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );
		if ( !cfg_group.autostop_air.value )
		{
			return false;
		}

		const auto speed_2d = velocity.length_2d( );
		if ( speed_2d <= 4.0f )
		{
			return false;
		}

		const auto& cv = velocity::game::latest_convars( );
		const auto sv_gravity = cv.gravity.value_or( 800.0f );
		const auto air_accel = cv.air_acceleration.value_or( 12.0f );

		const auto inac_jump_initial = memory::safe_read<float>( shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyJumpInitial" } ) ).value_or( 0.0f );
		const auto inac_jump_apex = memory::safe_read<float>( shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyJumpApex" } ) ).value_or( 0.0f );
		const auto shootable_threshold = inac_jump_apex + 0.002f;
		const auto air_inaccuracy = g_shared.get_air_inaccuracy( velocity.z, inac_jump_initial, inac_jump_apex );

		// Inside apex accuracy window or descending just past apex: brake cleanly to zero horizontal drift.
		if ( air_inaccuracy <= shootable_threshold || ( velocity.z <= 90.0f && velocity.z >= -160.0f ) )
		{
			return true;
		}

		// Falling too fast off a high drop without apex accuracy.
		if ( velocity.z < -160.0f )
		{
			return false;
		}

		// Rising toward apex: compute ticks until apex accuracy window and start braking on time.
		auto sim_vz = velocity.z;
		auto ticks_to_shootable{ 0 };
		for ( auto i = 1; i <= 32; ++i )
		{
			sim_vz -= sv_gravity * cstypes::tick_interval;
			if ( g_shared.get_air_inaccuracy( sim_vz, inac_jump_initial, inac_jump_apex ) <= shootable_threshold ||
				 std::abs( sim_vz ) <= 85.0f )
			{
				ticks_to_shootable = i;
				break;
			}
		}
		if ( ticks_to_shootable == 0 )
		{
			return false;
		}

		// Source 2 AirAccelerate braking uses weapon wishspeed (not the 30u addspeed cap).
		const float max_speed = memory::safe_read<float>( shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flMaxSpeed" } ) ).value_or( 250.0f );
		const float decel_per_tick = std::max( max_speed * air_accel * cstypes::tick_interval, 15.0f );
		const int ticks_to_brake = static_cast<int>( std::ceil( speed_2d / decel_per_tick ) );

		return ticks_to_shootable <= ticks_to_brake + 2;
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
