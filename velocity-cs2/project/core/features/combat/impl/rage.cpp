#include <core/features/combat/antiaim_state.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/shot_target.hpp>
#include <core/features/combat/pose_equivalence.hpp>
#include <core/features/combat/record_selection.hpp>
#include <core/features/combat/history_timing.hpp>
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
#include <utilities/cstypes.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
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

	void rage::on_create_move( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage )
	{
		// Settle shot diagnostics from the command path as well as the HUD render
		// path, so miss reasons remain available when the overlay is disabled.
		features::misc::g_shot_logs.tick( );
		m_debug_points.clear( );
		this->run_command( cmd, camera_view, allow_rage );
		// Debug drawing may drop a frame, but input must never wait for rendering.
		std::unique_lock lock( m_debug_mtx, std::try_to_lock );
		if ( lock.owns_lock( ) )
		{
			m_published_debug_points.swap( m_debug_points );
		}
	}

	void rage::run_command( velocity::game::native_command* cmd, const math::vector3& camera_view, bool allow_rage )
	{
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
		this->m_revolver_secondary = false;
		this->m_should_stop = false;
		this->m_firing_this_tick = false;
		this->m_release_duck_for_shot = false;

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
			const auto inac_jump_initial = memory::safe_read<float>( shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyJumpInitial" } ) ).value_or( 0.0f );
			const auto inac_jump_apex = memory::safe_read<float>( shared_ctx.weapon_vdata + combat_offset( { "CCSWeaponBaseVData", "m_flInaccuracyJumpApex" } ) ).value_or( 0.0f );
			const float future_inac = g_shared.get_inaccuracy_at_velocity( local_pawn, { sim_vel.x, sim_vel.y, 0.0f } ) +
									  g_shared.get_air_inaccuracy( sim_vel.z, inac_jump_initial, inac_jump_apex );
			return stop_prediction{ .eye = sim_eye, .inaccuracy = future_inac };
		}

		const auto will_stop = ctx.on_ground && ( speed > ctx.accurate_threshold || ( ctx.is_scoped && speed > 1.0f ) );

		if ( !will_stop )
		{
			return std::nullopt;
		}

		auto sim_vel = local.velocity;
		sim_vel.z = 0.0f;

		const auto& cv = velocity::game::latest_convars( );
		const auto sv_friction = cv.friction.value_or( 5.2f );
		const auto sv_stopspeed = cv.stop_speed.value_or( 80.0f );
		const auto sv_accelerate = cv.acceleration.value_or( 5.5f );

		const auto entities = velocity::game::runtime_entities( );
		const auto pawn_rec = entities ? entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto local_pawn = pawn_rec ? pawn_rec->object : 0;

		const auto movement_services = local_pawn
			? memory::safe_read<std::uintptr_t>( local_pawn + combat_offset( { "C_BasePlayerPawn", "m_pMovementServices" } ) ).value_or( 0 )
			: 0;
		const auto prestate = systems::prediction::capture_prestate( local_pawn, movement_services );
		const auto surface_friction = prestate ? prestate->surface_friction : 1.0f;
		const auto max_move_speed = movement_services
			? memory::safe_read<float>( movement_services + combat_offset( { "CPlayer_MovementServices", "m_flMaxspeed" } ) ).value_or( 250.0f )
			: 250.0f;

		for ( auto i = 0; i < 15; ++i )
		{
			const auto sim_speed = sim_vel.length_2d( );
			if ( sim_speed < 1.0f )
			{
				break;
			}

			const auto control = std::fmaxf( sim_speed, sv_stopspeed );
			const auto drop = sv_friction * surface_friction * control * cstypes::tick_interval;
			auto new_speed = std::fmaxf( sim_speed - drop, 0.0f );
			auto accel = sv_accelerate;

			if ( shared_ctx.is_scoped )
			{
				const auto weapon_ratio = std::fminf( 1.0f, shared_ctx.weapon_max_speed / 250.0f );
				const auto scoped_max = std::fmaxf( 250.0f, max_move_speed ) * weapon_ratio * 0.52f;

				if ( new_speed > scoped_max - 5.0f )
				{
					const auto t = 1.0f - std::fmaxf( 0.0f, new_speed - ( scoped_max - 5.0f ) ) / std::fmaxf( 0.01f, 5.0f );
					accel *= std::clamp( t, 0.0f, 1.0f );
				}
			}

			const auto accel_speed = std::fminf( accel * shared_ctx.weapon_max_speed * surface_friction * cstypes::tick_interval, new_speed );
			new_speed = std::fmaxf( new_speed - accel_speed, 0.0f );

			if ( new_speed > 0.0f )
			{
				sim_vel *= ( new_speed / sim_speed );
			}
			else
			{
				sim_vel = { };
				break;
			}
		}

		const auto avg_vel = ( local.velocity + sim_vel ) * 0.5f;
		const auto stop_ticks = g_shared.calculate_stop_ticks( local.velocity, shared_ctx.weapon_max_speed, local_pawn );
		const auto stop_time = static_cast<float>( stop_ticks ) * cstypes::tick_interval;

		return stop_prediction{
			.eye = {
				current_eye.x + avg_vel.x * stop_time,
				current_eye.y + avg_vel.y * stop_time,
				current_eye.z
			},
			.inaccuracy = g_shared.get_inaccuracy_at_velocity( local_pawn, sim_vel )
		};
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

		if ( !settings::g_combat.m_ragebot.enabled.value )
		{
			m_fire_delay.reset( );
			return;
		}

		auto& shared_ctx = g_shared.ctx( );
		const auto& config = settings::g_combat.m_ragebot.get_group( shared_ctx.weapon_type );
		const auto autostop_enabled = config.autostop.value;

		auto candidates = this->gather_candidates( local );


		if ( candidates.empty( ) )
		{
			m_fire_delay.reset( );
			return;
		}

		auto eye_candidates = g_shared.sh( ).get_candidates( );
		if ( eye_candidates.count == 0 )
		{
			eye_candidates.entries[ 0 ].position = g_shared.get_shoot_position( );
			eye_candidates.entries[ 0 ].is_uninterpolated = true;
			eye_candidates.count = 1;
		}
		const auto scan_from_eye_candidates = [ & ]( const math::vector3& eye_offset, float inaccuracy ) {
			std::vector<scan_hit> hits_out;

			for ( auto i = 0; i < eye_candidates.count; ++i )
			{
				const auto eye = eye_candidates.entries[ i ].position + eye_offset;
				if ( !std::isfinite( eye.x ) || !std::isfinite( eye.y ) || !std::isfinite( eye.z ) || eye.length_sqr( ) < .01f ) continue;
				auto hits = this->scan_players( eye, inaccuracy, ctx, candidates, local );
				auto found_direct{ false };

				for ( auto& hit : hits )
				{
					auto source_eye = eye_candidates.entries[ i ];
					source_eye.position = eye;
					hit.source_eye = source_eye;
					found_direct = found_direct || !hit.penetrated;
					hits_out.push_back( std::move( hit ) );
				}

				if ( found_direct )
				{
					break;
				}
			}

			return hits_out;
		};

		const auto duckpeek_active = settings::g_combat.m_duckpeek.enabled.value && ctx.on_ground;
		const auto standing_inaccuracy = duckpeek_active ? this->get_standing_inaccuracy( local, ctx ) : ctx.predicted_inaccuracy;
		if ( duckpeek_active && !this->m_duckpeek_reduck )
		{
			const auto height_delta = ctx.standing_eye_delta;
			const auto planned_hits = scan_from_eye_candidates( { 0.0f, 0.0f, height_delta }, standing_inaccuracy );
			const auto planned = this->select_best( ctx, planned_hits, standing_inaccuracy );
			const auto needed = config.hitchance_override.value ? config.hitchance_override_value.value / 100.0f : config.hitchance.value / 100.0f;
			this->m_release_duck_for_shot = planned.valid;
			if ( autostop_enabled && planned.valid && !config.no_spread.value && planned.hitchance < needed )
			{
				this->m_should_stop = true;
			}
		}

		if ( config.no_spread.value )
		{
			shared_ctx.inaccuracy = g_shared.get_inaccuracy( false );
			auto all_hits = scan_from_eye_candidates( { }, shared_ctx.inaccuracy );

			if ( all_hits.empty( ) )
			{
				m_fire_delay.reset( );
				return;
			}

			const auto best = this->select_best( ctx, all_hits, shared_ctx.inaccuracy );
			if ( !best.valid )
			{
				m_fire_delay.reset( );
				return;
			}
			const bool delay_ready = m_fire_delay.observe( best.hit.record ? best.hit.record->pawn_handle : 0, shared_ctx.weapon, settings::g_combat.m_ragebot.fire_delay_ms.value );

			this->m_revolver_shot_viable = delay_ready;
			this->m_revolver_target_viable = true;
			if ( !allow_fire || !delay_ready )
			{
				return;
			}

			this->fire_gun( cmd, best, false, best.hit.source_eye.position, local );
			if ( duckpeek_active && this->m_firing_this_tick )
			{
				this->m_duckpeek_reduck = true;
				this->m_release_duck_for_shot = false;
			}
			return;
		}

		const auto primary_eye = eye_candidates.entries[ 0 ].position;
		auto current_hits = scan_from_eye_candidates( { }, ctx.predicted_inaccuracy );
		const auto best = this->select_best( ctx, current_hits, ctx.predicted_inaccuracy );



		if ( allow_fire && cmd && settings::g_combat.m_autos.scope.value && settings::g_combat.m_ragebot.enabled.value &&
			 shared_ctx.weapon_type == cstypes::weapon_type::sniper && !shared_ctx.is_scoped && best.valid )
		{
			if ( autostop_enabled && !ctx.on_ground && this->should_stop_movement( ctx ) )
			{
				this->m_should_stop = true;
			}
			// Scope is a toggle. Wait for the predicted/networked state before retrying;
			// issuing a fresh click for every target scan can immediately undo the zoom.
			static std::uintptr_t scope_weapon{};
			static auto next_scope = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now( );
			if ( scope_weapon != shared_ctx.weapon ) { scope_weapon = shared_ctx.weapon; next_scope = {}; }
			if ( now >= next_scope && !( cmd->buttons.value & cstypes::command_buttons::in_second_attack ) )
			{
				cmd->buttons.value |= cstypes::command_buttons::in_second_attack;
				cmd->buttons.changed |= cstypes::command_buttons::in_second_attack;
				cmd->buttons.scroll &= ~cstypes::command_buttons::in_second_attack;
				next_scope = now + std::chrono::milliseconds( 500 );
				
			}
			return;
		}

		const auto needed_hc = config.hitchance_override.value
			? static_cast<float>( config.hitchance_override_value ) / 100.0f
			: static_cast<float>( config.hitchance ) / 100.0f;
		const auto actual_hc = best.valid ? best.hitchance : 0.0f;

		const auto accurate = best.valid && actual_hc >= needed_hc;
		const auto& groups = settings::g_combat.m_ragebot.groups;
		const auto group_index = &config - groups.data( );
		const bool force_bound = ( m_force_shot_binds.load( std::memory_order_relaxed ) & ( std::uint32_t{ 1 } << group_index ) ) != 0;
		const auto force_enabled = ctx.on_ground ? force_bound : config.force_shot_air.value || ( force_bound && ctx.velocity.length_2d( ) <= .1f );
		const auto force = best.valid && force_enabled && g_shared.is_max_accuracy( ctx.predicted_inaccuracy );
		const auto shot_viable = accurate || force;

		if ( autostop_enabled && !shot_viable && this->should_stop_movement( ctx ) )
		{
			const auto stop = config.autostop_early.value ? this->predict_stop( ctx, primary_eye, local ) : std::nullopt;
			if ( stop )
			{
				const auto future_offset = stop->eye - primary_eye;
				auto planned_hits = scan_from_eye_candidates( future_offset, stop->inaccuracy );
				const auto planned = this->select_best( ctx, planned_hits, stop->inaccuracy );
				this->m_should_stop = this->m_should_stop || planned.valid || best.valid;
			}
			else
			{
				this->m_should_stop = this->m_should_stop || best.valid;
			}
		}

		if ( !best.valid )
		{
			m_fire_delay.reset( );
			return;
		}

		this->m_revolver_target_viable = true;
		const bool delay_ready = m_fire_delay.observe( best.hit.record ? best.hit.record->pawn_handle : 0, shared_ctx.weapon, settings::g_combat.m_ragebot.fire_delay_ms.value );
		if ( duckpeek_active && allow_fire )
		{
			if ( shot_viable )
			{
				this->m_release_duck_for_shot = true;
			}
		}

		auto ready_to_fire = shot_viable;
		if ( duckpeek_active )
		{
			ready_to_fire = ready_to_fire && !this->m_duckpeek_reduck;
		}

		this->m_revolver_shot_viable = ready_to_fire && delay_ready;
		if ( ready_to_fire && allow_fire && delay_ready )
		{
			this->fire_gun( cmd, best, force, best.hit.source_eye.position, local );

			if ( duckpeek_active && this->m_firing_this_tick )
			{
				this->m_duckpeek_reduck = true;
				this->m_release_duck_for_shot = false;
			}
		}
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

		const auto& config = settings::g_combat.m_ragebot.get_group( g_shared.ctx( ).weapon_type );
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

		const auto required_hc = config.hitchance_override.value
			? static_cast<float>( config.hitchance_override_value )
			: static_cast<float>( config.hitchance );
		this->m_revolver_secondary = config.no_spread.value || required_hc <= 35.0f;

		if ( this->m_revolver_secondary )
		{
			cancel_cock( );
			const auto mode_address = g_shared.ctx( ).weapon + combat_offset( { "C_CSWeaponBase", "m_weaponMode" } );
			const auto old_mode = memory::safe_read<int>( mode_address ).value_or( 0 );
			auto& shared = g_shared.ctx( );
			const auto old_inaccuracy = shared.inaccuracy;
			const auto old_spread = shared.spread;
			( void )memory::safe_write<int>( mode_address, 1 );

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

			( void )memory::safe_write<int>( mode_address, old_mode );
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
		const auto old_mode = memory::safe_read<int>( mode_address ).value_or( 0 );
		struct mode_restore { std::uintptr_t address; int value; ~mode_restore( ) { ( void )memory::safe_write<int>( address, value ); } } restore_mode{ mode_address, old_mode };
		( void )memory::safe_write<int>( mode_address, 0 );

		auto primary_ctx = ctx;
		primary_ctx.spread = g_shared.get_spread( );
		primary_ctx.predicted_inaccuracy = g_shared.get_inaccuracy( false );
		this->run_gun( cmd, primary_ctx, local, false );

		const auto tick = ( local_controller
			? memory::safe_read<int>( local_controller + combat_offset( { "CBasePlayerController", "m_nTickBase" } ) ).value_or( 0 )
			: 0 ) + 1;
		const auto ready_tick = memory::safe_read<int>( g_shared.ctx( ).weapon + combat_offset( { "C_CSWeaponBase", "m_nPostponeFireReadyTicks" } ) ).value_or( 0 );
		const auto ready_frac = memory::safe_read<float>( g_shared.ctx( ).weapon + combat_offset( { "C_CSWeaponBase", "m_flPostponeFireReadyFrac" } ) ).value_or( 0.0f );
		const auto ready = ready_tick > 0 && ( tick > ready_tick || ( tick == ready_tick && 0.0f >= ready_frac ) );
		const auto next_primary = memory::safe_read<int>( g_shared.ctx( ).weapon + combat_offset( { "C_BasePlayerWeapon", "m_nNextPrimaryAttackTick" } ) ).value_or( 0 );
		const auto primary_available = tick >= next_primary && tick >= g_shared.last_shoot_tick( ) + 2;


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
					append_reused_record_hits( candidate_hits, begin, count, cand.records[ri] );
					continue;
				}

				auto hits = this->scan_player( eye, inaccuracy, ctx, cand, cand.records[ ri ], local );
				const auto& config = settings::g_combat.m_ragebot.get_group( g_shared.ctx( ).weapon_type );
				const auto needed = ( config.hitchance_override.value ? config.hitchance_override_value.value : config.hitchance.value ) / 100.f;
				bool has_accurate_direct_hit = false;
				int checked_direct_hits = 0;
				for ( auto& hit : hits )
				{
					if ( hit.penetrated ) continue;
					// Limit the early check; unresolved candidates are still evaluated
					// by select_best after the remaining records have been scanned.
					if ( checked_direct_hits++ >= 8 ) break;
					if ( config.no_spread.value ) hit.measured_hitchance = 1.f;
					else if ( hit.bone_index >= 0 && hit.bone_index < record->bone_count && hit.bone_index < 128 )
						hit.measured_hitchance = g_shared.calculate_hitchance( eye, hit.aim_angle, hit.hitbox,
							record->bones[ hit.bone_index ], inaccuracy, ctx.spread );
					if ( direct_record_satisfies_hitchance( false, hit.measured_hitchance, needed ) )
					{
						has_accurate_direct_hit = true;
						break;
					}
				}

				scanned[scanned_count++] = { record, candidate_hits.size(), hits.size(), ri };
				for ( auto& h : hits )
				{
					candidate_hits.push_back( std::move( h ) );
				}

				if ( has_accurate_direct_hit )
				{
					break;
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
			for ( const auto& previous : cand.penetration_contexts )
			{
				if ( !previous || !previous->record || previous->target_pawn != cand.pawn || !previous->hitboxes.count ||
					!record->game_scene_node || previous->record->game_scene_node != record->game_scene_node ) continue;

				cached_context = *previous;
				cached_context->record = record;
				break;
			}

			if ( !cached_context )
			{
				cached_context = g_shared.pen( ).prepare_target( cand.pawn, record );
				cached_context->require_native_penetration = true;
				cached_context->native_trace = velocity::game::prepare_native_bullet_context( );
			}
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
			if ( !config.debug_multipoints.value && maximum_damage < cand.min_damage )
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
		std::array<bool, 19> center_sufficient{ };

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
			if ( !tp.is_center && tp.hitbox_index >= 0 && tp.hitbox_index < static_cast<int>( center_sufficient.size( ) ) && center_sufficient[ tp.hitbox_index ] )
			{
				continue;
			}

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
			if ( !g_shared.pen( ).run( eye, tp.position, pen_ctx, local_pawn, local.team, pen, trace_mask, trace_layer, cand.min_damage, hitgroup, batch ) )
			{
				continue;
			}

			if ( pen.damage < cand.min_damage )
			{
				continue;
			}
			// fire_gun cannot validate a wallbang against a historical or predicted
			// collision pose. Do not let such a point suppress a shootable target.
			if ( !record_passes_penetration_gate( pen.penetrated, record->current_pose ) )
			{
				continue;
			}

			if ( tp.is_center && tp.hitbox_index >= 0 && tp.hitbox_index < static_cast<int>( center_sufficient.size( ) ) )
			{
				center_sufficient[ tp.hitbox_index ] = !pen.penetrated || pen.damage >= static_cast<float>( cand.health );
			}

			scan_hit h{ };
			h.position = tp.position;
			h.aim_angle = aim;
			h.damage = pen.damage;
			h.fov = fov;
			h.hitbox_index = tp.hitbox_index;
			h.hitgroup = pen.hitgroup;
			h.bone_index = tp.bone_index;
			h.hitbox = tp.hitbox;
			h.is_center = tp.is_center;
			h.penetrated = pen.penetrated;
			h.pawn = cand.pawn;
			h.health = cand.health;
			h.record = record;

			results.push_back( h );
		}


		return results;
	}

	rage::target rage::select_best( const aim_context& aim_ctx, const std::vector<scan_hit>& hits, float eval_inaccuracy ) const
	{
		auto hitgroup_priority = []( int hitbox_index ) -> int {
			if ( hitbox_index == 0 ) { return 4; }
			if ( hitbox_index >= 1 && hitbox_index <= 6 ) { return 3; }
			if ( hitbox_index >= 13 && hitbox_index <= 18 ) { return 2; }
			if ( hitbox_index >= 7 && hitbox_index <= 12 ) { return 1; }
			return 0;
		};

		struct record_group {
			shared::lagcomp::record* record;
			std::vector<int> hit_indices;
		};

		std::vector<record_group> groups;
		groups.reserve( 16 );

		for ( auto i = 0; i < static_cast<int>( hits.size( ) ); ++i )
		{
			auto rec = hits[ i ].record;
			auto found{ false };

			for ( auto& g : groups )
			{
				if ( g.record == rec )
				{
					g.hit_indices.push_back( i );
					found = true;
					break;
				}
			}

			if ( !found )
			{
				record_group g{ };
				g.record = rec;
				g.hit_indices.reserve( 16 );
				g.hit_indices.push_back( i );
				groups.push_back( std::move( g ) );
			}
		}

		constexpr auto top_k_per_record{ 8 };

		auto cheap_score = [ & ]( const scan_hit& h ) -> float {
			const auto lethal_bonus = h.damage >= static_cast<float>( h.health ) ? 100000.0f : 0.0f;
			const auto direct_bonus = h.penetrated ? 0.0f : 5000.0f;
			const auto center_bonus = h.is_center ? 2000.0f : 0.0f;

			return lethal_bonus + direct_bonus + center_bonus + h.damage * 20.0f +
				static_cast<float>( hitgroup_priority( h.hitbox_index ) ) * 10.0f - h.fov;
		};

		for ( auto& group : groups )
		{
			if ( static_cast<int>( group.hit_indices.size( ) ) <= top_k_per_record )
			{
				continue;
			}

			std::partial_sort(
				group.hit_indices.begin( ),
				group.hit_indices.begin( ) + top_k_per_record,
				group.hit_indices.end( ),
				[ & ]( int a, int b ) { return cheap_score( hits[ a ] ) > cheap_score( hits[ b ] ); }
			);

		}

		struct evaluated_hit {
			int hit_index;
			float hitchance;
			float score;
		};

		std::vector<evaluated_hit> evaluated;
		evaluated.reserve( hits.size( ) );

		const auto& config = settings::g_combat.m_ragebot.get_group( g_shared.ctx( ).weapon_type );
		const auto needed_hc = config.hitchance_override.value
			? static_cast<float>( config.hitchance_override_value ) / 100.0f
			: static_cast<float>( config.hitchance ) / 100.0f;

		for ( auto& group : groups )
		{
			if ( !group.record || !group.record->valid )
			{
				continue;
			}

			int inspected = 0;
			bool found_viable = false;
			for ( const auto idx : group.hit_indices )
			{
				if ( !scan_more_hitchance_points( inspected, top_k_per_record, found_viable ) ) break;
				++inspected;
				const auto& h = hits[ idx ];
				if ( !h.record || !h.record->valid || h.bone_index < 0 || h.bone_index >= h.record->bone_count || h.bone_index >= 128 )
				{
					continue;
				}

				const auto& bone = group.record->bones[ h.bone_index ];
				const auto measured_hc = config.no_spread.value
					? std::optional<float>{1.0f}
					: h.measured_hitchance ? h.measured_hitchance
					: g_shared.calculate_hitchance( h.source_eye.position, h.aim_angle, h.hitbox, bone, eval_inaccuracy, aim_ctx.spread );
				if ( !measured_hc )
				{
					continue;
				}
				const auto hc = *measured_hc;
				const auto hp = static_cast<float>( h.health );
				const auto can_kill = h.damage + 0.5f >= hp;
				const auto passes_hitchance = config.no_spread.value || hc + 0.0001f >= needed_hc;
				found_viable = found_viable || passes_hitchance;
				auto score = passes_hitchance ? 1000000.0f : 0.0f;

				const bool target_airborne = !( h.record->flags & 1u );
				const float target_speed = h.record->velocity.length_2d( );
				const bool is_body = ( h.hitbox_index >= 2 && h.hitbox_index <= 6 );

				if ( can_kill )
				{
					score += 100000.0f + hc * 15000.0f;
					// Prefer guaranteed high-hitchance lethal body shots over risky head shots,
					// especially against airborne or fast-strafing targets.
					if ( is_body && passes_hitchance &&
						 ( hc >= needed_hc + 0.06f || h.is_center || target_airborne || target_speed > 180.0f ) )
					{
						score += target_airborne ? 11500.0f : 7000.0f;
					}
				}
				else
				{
					score += h.damage * hc * 120.0f + h.damage * 6.5f;
					if ( h.hitbox_index == 0 && passes_hitchance && !target_airborne )
					{
						score += 5500.0f;
					}
					else if ( is_body && passes_hitchance && target_airborne )
					{
						score += 3200.0f;
					}
				}

				score += h.penetrated ? 0.0f : 1200.0f;
				score += h.is_center ? 1600.0f : 0.0f;
				// Prefer verified observed/lagcomp records over extrapolated guesses when both pass hitchance
				score += h.record->extrapolated ? -4500.0f : 0.0f;
				// Favor finishing low-HP threats cleanly on near-ties
				score += std::clamp( ( 100.0f - hp ) * 8.0f, 0.0f, 800.0f );
				score += static_cast<float>( hitgroup_priority( h.hitbox_index ) ) * 4.0f;
				score -= h.fov * 0.1f;

				evaluated.push_back( evaluated_hit{ idx, hc, score } );
				if ( can_kill && passes_hitchance && h.is_center && !h.penetrated )
				{
					break;
				}
			}
		}

		target best{ };

		for ( const auto& e : evaluated )
		{
			if ( e.hit_index < 0 || e.hit_index >= static_cast<int>( hits.size( ) ) )
			{
				continue;
			}

			const auto& h = hits[ e.hit_index ];
			if ( !h.record || !h.record->valid )
			{
				continue;
			}

			auto is_better = !best.valid || e.score > best.score;
			if ( best.valid && std::fabsf( e.score - best.score ) < 0.01f )
			{
				if ( h.record->tick != best.hit.record->tick )
				{
					is_better = h.record->tick > best.hit.record->tick;
				}
				else if ( h.is_center != best.hit.is_center )
				{
					is_better = h.is_center;
				}
				else
				{
					is_better = h.fov < best.hit.fov;
				}
			}

			if ( is_better )
			{
				best.hit = h;
				best.hitchance = e.hitchance;
				best.score = e.score;
				best.valid = true;
			}
		}

		return best;
	}

	float rage::evaluate_hitchance( const scan_hit& hit, const aim_context& ctx, float inaccuracy ) const
	{
		if ( !hit.record || !hit.record->valid || hit.bone_index < 0 || hit.bone_index >= hit.record->bone_count || hit.bone_index >= 128 )
		{
			return 0.0f;
		}

		return g_shared.calculate_hitchance( hit.source_eye.position, hit.aim_angle, hit.hitbox, hit.record->bones[ hit.bone_index ], inaccuracy, ctx.spread ).value_or( 0.f );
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

	void rage::fire_gun( velocity::game::native_command* cmd, const target& tgt, bool force_available, const math::vector3& shoot_eye, const velocity::game::local_player& local )
	{
		if ( !cmd || !tgt.hit.record || !tgt.hit.record->valid )
		{
			return;
		}
		const auto shot_entities = velocity::game::runtime_entities( );
		const auto shot_pawn = shot_entities ? shot_entities->by_handle( local.pawn_handle ) : std::nullopt;
		const auto current_eye = shot_pawn ? g_shared.get_eye_position( shot_pawn->object ) : math::vector3{ INFINITY, INFINITY, INFINITY };
		const auto target_pawn = shot_entities ? shot_entities->by_handle( tgt.hit.record->pawn_handle ) : std::nullopt;
		if ( !target_pawn ) return;
		const auto target_status = validate_shot_target( target_pawn->object, tgt.hit.pawn, tgt.hit.record->game_scene_node,
			combat_offset( { "C_BaseEntity", "m_iHealth" } ), combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } ) );
		if ( target_status != shot_target_status::valid ) return;
		if ( memory::safe_read<std::uint8_t>( tgt.hit.record->game_scene_node + combat_offset( { "CGameSceneNode", "m_bDormant" } ) ) != 0 ) return;
		if ( !std::isfinite( shoot_eye.x ) || !std::isfinite( shoot_eye.y ) || !std::isfinite( shoot_eye.z ) ||
			 !std::isfinite( current_eye.x ) || !std::isfinite( current_eye.y ) || !std::isfinite( current_eye.z ) ||
			 shoot_eye.length_sqr( ) < .01f || ( shoot_eye - current_eye ).length_sqr( ) > 128.f * 128.f ||
			 ( !tgt.hit.record->extrapolated && !tgt.hit.record->is_valid( ) ) ) return;
		// A shot made while moving can be simulated from a later position within
		// the command. Recheck the same target from a one-tick movement envelope;
		// this guards corner peeks where the trace is valid only at one endpoint.
		const auto& weapon_state = g_shared.ctx( );
		const auto& shot_group = settings::g_combat.m_ragebot.get_group( weapon_state.weapon_type );
		const bool live_scout = weapon_state.item_def_idx == cstypes::item_definition_index::weapon_ssg_08 && !shot_group.no_spread.value && tgt.hit.record->current_pose;
		const int required_percent = shot_group.hitchance_override.value ? shot_group.hitchance_override_value.value : shot_group.hitchance.value;
		bool was_forced = force_available && tgt.hitchance < required_percent / 100.f;
		// The old line-trace damage model can report a lethal shot through a
		// solid wall. Validate selected wallbangs with the engine's bullet trace.
		// Historical poses are not installed into native tracing yet.
		if ( tgt.hit.penetrated || ( live_scout && shot_pawn ) )
		{
			if ( !shot_pawn || !tgt.hit.record->current_pose ) return;

			const auto& weapon = g_shared.pen( ).get_weapon_data( );
			const auto backend = velocity::game::prepare_native_bullet_context( );
			const auto trace_bullet = [&]( const math::vector3& end, int command ) -> std::optional<velocity::game::native_bullet_observation> {
				if ( !backend ) return {};
				return velocity::game::observe_native_bullet( command, shoot_eye, end, shot_pawn->object, tgt.hit.record->pawn_handle,
					local.team, weapon.damage, weapon.penetration, weapon.range_modifier, weapon.range, &*backend );
			};
			const auto native = trace_bullet( tgt.hit.position, cmd->number );
			if ( tgt.hit.penetrated )
			{
				if ( !native || native->status != 0 ) return;
				if ( !native->matches_hit( tgt.hit.hitgroup, true ) ) return;

				const auto context = g_shared.pen( ).prepare_target( tgt.hit.pawn, tgt.hit.record );
				const auto minimum = get_min_damage( shot_group, tgt.hit.health, shot_group.min_damage_override.value );
				const auto scaled = g_shared.pen( ).scale_native_damage( native->damage, native->hitgroup, context );
				if ( scaled < minimum ) return;

				if ( live_scout && required_percent > 0 && !was_forced && ( weapon_state.inaccuracy > 0.f || weapon_state.spread > 0.f ) &&
					!velocity::game::latest_convars( ).weapon_accuracy_nospread.value_or( false ) )
				{
					math::vector3 forward{}, left{}, up{};
					math::helpers::angle_vectors_left( tgt.hit.aim_angle, &forward, &left, &up );
					const auto distance = ( tgt.hit.position - shoot_eye ).length( );
					const auto viable = wall_samples_pass( required_percent, [&]( int sample ) {
						const auto offset = g_shared.calculate_spread( sample, weapon_state.inaccuracy, weapon_state.spread, weapon_state.recoil_index, weapon_state.item_def_idx, weapon_state.num_bullets );
						if ( !std::isfinite( offset.x ) || !std::isfinite( offset.y ) ) return false;

						const auto direction = ( forward + left * offset.x + up * offset.y ).normalized( );
						const auto hit = trace_bullet( shoot_eye + direction * distance, -1 );
						return hit && hit->status == 0 && hit->hitgroup == tgt.hit.hitgroup && g_shared.pen( ).scale_native_damage( hit->damage, hit->hitgroup, context ) >= minimum;
					} );
					if ( !viable && !force_available ) return;
					was_forced = !viable;
				}
			}
			else if ( !native || !native->matches_hit( tgt.hit.hitgroup, false ) )
			{
				return;
			}
		}
		if ( shot_group.no_spread.value && shot_pawn && std::isfinite( local.velocity.x ) && std::isfinite( local.velocity.y ) &&
			 std::isfinite( local.velocity.z ) && local.velocity.length_sqr( ) > 20.f * 20.f )
		{
			const auto pen_context = g_shared.pen( ).prepare_target( tgt.hit.pawn, tgt.hit.record );
			const auto minimum = get_min_damage( shot_group, tgt.hit.health, shot_group.min_damage_override.value );
			for ( const float direction : { -1.f, 1.f } )
			{
				const auto predicted_eye = shoot_eye + local.velocity * ( direction * cstypes::tick_interval );
				shared::penetration::result check{};
				if ( !g_shared.pen( ).run( predicted_eye, tgt.hit.position, pen_context, shot_pawn->object, local.team, check ) ||
					 check.hitgroup != tgt.hit.hitgroup || check.damage < minimum )
				{
					this->m_firing_this_tick = false;
					return;
				}
			}
		}
		const auto rewind = settings::g_combat.m_ragebot.backtrack.value && !tgt.hit.record->current_pose && !tgt.hit.record->extrapolated;
		if ( !velocity::game::prepare_command_history( *cmd ) )
		{
			return;
		}

		auto* base = proto::impl_ptr<proto::base_usercmd_pb>( cmd->message.m_base );
		const auto history_index = cmd->message.input_history_size( ) - 1;
		auto* entry = cmd->message.mutable_input_history( history_index );
		if ( !entry ) return;

		const auto ctrl_rec = shot_entities->by_handle( local.controller_handle );
		const auto local_controller = ctrl_rec ? ctrl_rec->object : 0;
		const auto local_pawn = shot_pawn ? shot_pawn->object : 0;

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
		const auto shot_punch = native_punch ? *native_punch : g_shared.get_aim_punch( local_pawn ) * ( config.no_spread.value ? 2.f : 1.f );
		auto aim_angle = config.no_spread.value ? math::helpers::calculate_angle( shoot_eye, tgt.hit.position ) : tgt.hit.aim_angle;
		if ( !std::isfinite( shot_punch.x ) || !std::isfinite( shot_punch.y ) )
		{
			return;
		}

		if ( !config.no_spread.value && !was_forced && required_percent > 0 && local_pawn &&
			 tgt.hit.bone_index >= 0 && tgt.hit.bone_index < tgt.hit.record->bone_count && tgt.hit.bone_index < 128 &&
			 !velocity::game::latest_convars( ).weapon_accuracy_nospread.value_or( false ) )
		{
			const auto& shot_convars = velocity::game::latest_convars( );
			const auto local_flags = memory::safe_read<std::uint32_t>( local_pawn + combat_offset( { "C_BaseEntity", "m_fFlags" } ) );
			const auto velocity_now = memory::safe_read<math::vector3>( local_pawn + combat_offset( { "C_BaseEntity", "m_vecAbsVelocity" } ) );
			if ( local_flags && !( *local_flags & 1u ) && velocity_now && shot_convars.gravity &&
				 std::isfinite( *shot_convars.gravity ) && *shot_convars.gravity >= 0.f && *shot_convars.gravity <= 2000.f )
			{
				auto projected = *velocity_now;
				projected.z -= *shot_convars.gravity * cstypes::tick_interval;
				const auto projected_inaccuracy = g_shared.get_inaccuracy_at_velocity( local_pawn, projected );
				const auto shot_spread = g_shared.get_spread( );
				if ( std::isfinite( projected_inaccuracy ) && projected_inaccuracy >= 0.f &&
					 std::isfinite( shot_spread ) && shot_spread >= 0.f )
				{
					const auto projected_hc = g_shared.calculate_hitchance(
						shoot_eye, aim_angle, tgt.hit.hitbox, tgt.hit.record->bones[ tgt.hit.bone_index ],
						projected_inaccuracy, shot_spread );
					if ( !projected_hc || *projected_hc + 0.0001f < static_cast<float>( required_percent ) / 100.f )
					{
						this->m_firing_this_tick = false;
						return;
					}
				}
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
				return;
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
			shared_ctx.spread = shot_spread;

			const auto corrected = g_shared.find_spread_correction( aim_angle, stamp_tick );
			if ( !corrected )
			{
				
				this->m_firing_this_tick = false;
				return;
			}
			aim_angle = *corrected;
			velocity::game::record_spread_diagnostic( cmd->number, stamp_tick, local_pawn, shared_ctx.weapon, aim_angle, shot_punch, shoot_eye, tgt.hit.position, shared_ctx.item_def_idx, shared_ctx.inaccuracy, shared_ctx.spread, shared_ctx.recoil_index );
			
		}

		this->m_firing_this_tick = true;
		g_shared.last_shoot_tick( ) = tick_base;
		g_shared.last_fire_time( ) = shared_ctx.current_time;

		const auto attack = this->m_revolver_secondary
			? cstypes::command_buttons::in_second_attack
			: cstypes::command_buttons::in_attack;

		const auto record_time = cstypes::tick_fraction::from_value( tgt.hit.record->simulation_time / cstypes::tick_interval );
		{
			if ( auto* angles = entry->mutable_view_angles( ) )
			{
				angles->set_x( aim_angle.x - shot_punch.x );
				angles->set_y( aim_angle.y - shot_punch.y );
				if ( config.no_spread.value )
				{
					angles->set_z( aim_angle.z );
				}
			}

			if ( rewind )
			{
				entry->set_render_tick_count( record_time.tick + 1 );
				entry->set_render_tick_fraction( 0.0f );
			}

			if ( rewrites_player_clock )
			{
				entry->set_player_tick_count( stamp_tick );
				entry->set_player_tick_fraction( stamp_frac );
			}

			if ( rewind && entry->has_sv_interp0( ) )
			{
				const auto interp = entry->mutable_sv_interp0( );
				interp->set_src_tick( -1 );
				interp->set_dst_tick( -1 );
				interp->set_frac( 0.0f );
			}

			if ( rewind && entry->has_sv_interp1( ) )
			{
				const auto interp = entry->mutable_sv_interp1( );
				interp->set_src_tick( -1 );
				interp->set_dst_tick( -1 );
				interp->set_frac( 0.0f );
			}

			if ( rewind && entry->has_cl_interp( ) )
			{
				entry->mutable_cl_interp( )->set_frac( 0.0f );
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
		punched_aim.z = 0.0f;
		auto command_aim = punched_aim;
		auto facing_angles = current_viewangles;
		if ( settings::g_combat.m_antiaim.enabled.value ) {
			if ( const auto yaw = features::combat::antiaim_state::current( ) ) {
				facing_angles.y = *yaw;
				const auto pitch = settings::g_combat.m_antiaim.pitch.value;
				if ( pitch == settings::combat::antiaim::pitch_mode::down ) facing_angles.x = 89.f;
				else if ( pitch == settings::combat::antiaim::pitch_mode::up ) facing_angles.x = -89.f;
			}
		}
		math::vector3 facing{};
		math::helpers::angle_vectors_left( facing_angles, &facing );
		const auto to_target = tgt.hit.position - shoot_eye;
		const auto distance = to_target.length( );
		if ( settings::g_combat.m_antiaim.hide_shots.value && distance > 0.001f )
		{
			const int hs_mode = std::clamp( settings::g_combat.m_antiaim.hide_shots_mode.value, 0, 2 );
			if ( hs_mode == 0 )
			{
				// Safe CS2 subtick Hide Shots: input_history carries the real aim while base viewangles
				// stay locked to the Anti-Aim pose (89/-89 pitch + AA yaw) so the head never pops up.
				command_aim.x = facing_angles.x;
				command_aim.y = facing_angles.y;
				if ( !settings::g_combat.m_antiaim.enabled.value )
				{
					command_aim.x = 89.0f;
					command_aim.y = std::remainderf( punched_aim.y + 180.0f, 360.0f );
				}
			}
			else if ( hs_mode == 1 )
			{
				// HvH pitch-flip Hide Shots (unconditional 179.9 pitch + 180 yaw flip)
				command_aim.x = 179.9f;
				command_aim.y = std::remainderf( punched_aim.y + 180.0f, 360.0f );
			}
			else if ( facing.dot( to_target / distance ) < 0.707107f )
			{
				// Adaptive HvH pitch-flip when angled away from target
				command_aim.x = 179.9f;
				command_aim.y = std::remainderf( punched_aim.y + 180.0f, 360.0f );
			}
		}
		rotate_movement( cmd, current_viewangles, command_aim );

		// The shot history retains the real aim while hide-on-shot changes the base pose.
		if ( base )
		{
			auto* angles = base->mutable_viewangles( );
			angles->set_x( command_aim.x );
			angles->set_y( command_aim.y );
			if ( config.no_spread.value )
			{
				angles->set_z( aim_angle.z );
			}
		}
		if ( settings::g_esp.m_player.m_chams.onshot.enabled.value )
		{
			const auto& record = *tgt.hit.record;
			features::esp::player::pending_onshot_pose.publish( tgt.hit.pawn, record.pawn_handle, cmd->number,
				std::span( record.bones ), record.bone_count );
		}
	}

	void rage::fire_melee( velocity::game::native_command* cmd, const target& tgt, const velocity::game::local_player& local )
	{
		if ( !cmd || !tgt.hit.record || !tgt.hit.record->valid )
		{
			return;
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
		g_shared.last_shoot_tick( ) = tick_base;

		const int target_ent_index = static_cast<int>( tgt.hit.record->pawn_handle & 0x7fff );
		const auto rewind = settings::g_combat.m_ragebot.backtrack.value && !tgt.hit.record->current_pose && !tgt.hit.record->extrapolated;
		if ( rewind ) shared::apply_backtrack( cmd->message, *tgt.hit.record, target_ent_index );

		const auto is_secondary = tgt.hit.attack_type == 1;
		const auto attack_button = is_secondary
			? cstypes::command_buttons::in_second_attack
			: cstypes::command_buttons::in_attack;

		cmd->buttons.value |= attack_button;
		cmd->buttons.changed |= attack_button;
		cmd->buttons.scroll |= attack_button;

		const auto history_size = cmd->message.input_history_size( );
		const auto history_index = history_size - 1;
		if ( history_size > 0 )
		{
			if ( is_secondary ) cmd->message.set_attack2_start_history_index( history_index );
			else cmd->message.set_attack1_start_history_index( history_index );
		}

		// The server replays the melee swing from the recorded input sample.
		const auto record_time = cstypes::tick_fraction::from_value( tgt.hit.record->simulation_time / cstypes::tick_interval );
		if ( auto* entry = history_index >= 0 ? cmd->message.mutable_input_history( history_index ) : nullptr )
		{
			if ( auto* angles = entry->mutable_view_angles( ) )
			{
				angles->set_x( tgt.hit.aim_angle.x );
				angles->set_y( tgt.hit.aim_angle.y );
			}

			if ( rewind )
			{
				entry->set_render_tick_count( record_time.tick + 1 );
				entry->set_render_tick_fraction( 0.0f );
			}

			if ( rewind && !tgt.hit.source_eye.is_uninterpolated )
			{
				auto tick_add = [ ]( int t, float f, int tick_delta, float frac_delta )
					{
						f += frac_delta;
						auto carry = static_cast< int >( std::floor( f ) );
						f -= static_cast< float >( carry );
						return std::pair{ t + tick_delta + carry, f };
					};

				const auto [stamp_tick, stamp_frac] = tick_add( tgt.hit.source_eye.player_tick, tgt.hit.source_eye.player_frac, tgt.hit.source_eye.lerp_ticks_int, tgt.hit.source_eye.lerp_ticks_frac );

				entry->set_player_tick_count( stamp_tick );
				entry->set_player_tick_fraction( stamp_frac );
			}

			if ( rewind && entry->has_sv_interp0( ) )
			{
				const auto interp = entry->mutable_sv_interp0( );
				interp->set_src_tick( -1 );
				interp->set_dst_tick( -1 );
				interp->set_frac( 0.0f );
			}

			if ( rewind && entry->has_sv_interp1( ) )
			{
				const auto interp = entry->mutable_sv_interp1( );
				interp->set_src_tick( -1 );
				interp->set_dst_tick( -1 );
				interp->set_frac( 0.0f );
			}

			if ( rewind && entry->has_cl_interp( ) )
			{
				entry->mutable_cl_interp( )->set_frac( 0.0f );
			}
		}

		if ( base )
		{
			auto* angles = base->mutable_viewangles( );
			angles->set_x( tgt.hit.aim_angle.x );
			angles->set_y( tgt.hit.aim_angle.y );
		}
	}

	std::vector<math::vector3> rage::generate_multipoints( const velocity::game::hitbox_entry& hitbox, const math::vector3& center, const math::quaternion& bone_rot, float pointscale, const math::vector3& shoot_pos, float inaccuracy ) const
	{
		std::vector<math::vector3> out;

		const bool is_head = ( hitbox.index == 0 );
		const bool is_limb = ( hitbox.index >= 7 && hitbox.index <= 18 );
		// Never place multipoints on the raw outer 100% capsule skin: server-side
		// animation/interp jitter turns razor-edge shots into occlusion/unknown misses.
		const float max_safe_scale = is_head ? 0.80f : is_limb ? 0.72f : 0.84f;
		auto scale = std::clamp( pointscale / 100.0f, 0.0f, 1.0f ) * max_safe_scale;
		if ( scale <= 0.01f )
		{
			return out;
		}

		const auto hb_mid = ( hitbox.mins + hitbox.maxs ) * 0.5f;
		const auto capsule_a = center + bone_rot.rotate_vector( hitbox.mins - hb_mid );
		const auto capsule_b = center + bone_rot.rotate_vector( hitbox.maxs - hb_mid );

		// Inset the working capsule radius by a server-safe margin so multipoints stay inside hittable geometry
		const float safe_radius = hitbox.radius > 0.001f
									  ? std::max( hitbox.radius * 0.55f,
												  hitbox.radius * ( is_head ? 0.86f : 0.90f ) - 0.35f )
									  : 0.0f;

		const auto& config = settings::g_combat.m_ragebot.get_group( g_shared.ctx( ).weapon_type );
		if ( config.dynamic_pointscale.value && safe_radius > 0.001f )
		{
			const auto cone = std::max( inaccuracy + g_shared.ctx( ).spread, 0.0f );
			const auto cone_radius = std::tanf( cone ) * ( center - shoot_pos ).length( );
			const auto automatic_scale = std::clamp( max_safe_scale - ( cone_radius * 1.25f ) / safe_radius, 0.0f, max_safe_scale );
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
				const auto extents = ( hitbox.maxs - hitbox.mins ) * 0.44f;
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
