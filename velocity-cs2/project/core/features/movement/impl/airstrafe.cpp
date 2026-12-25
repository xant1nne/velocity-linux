
// ================================================================================
// Original upload at: @imguisource_bot
// Channels: @ImGui_Source_FIXNEY (ImGui Source), @il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <core/settings.hpp>
#include <utilities/cstypes.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace features::movement {
	namespace {
		constexpr int k_max_subticks = 16;

		[[nodiscard]] float stamina_scaled_wishspeed( float base_max_speed, float stamina )
		{
			if ( stamina <= 0.0f )
			{
				return base_max_speed;
			}
			const auto scale = std::clamp( 1.0f - stamina / 100.0f, 0.0f, 1.0f );
			return base_max_speed * scale * scale;
		}

		math::vector2 emit_bounded_impulse_delta(
			proto::subtick_move_step& step, math::vector3& setup_prev, math::vector3& validate_prev,
			const math::vector2& desired )
		{
			const auto dx = std::clamp( desired.x - setup_prev.x, -1.999f - validate_prev.x, 1.999f - validate_prev.x );
			const auto dy = std::clamp( desired.y - setup_prev.y, -1.999f - validate_prev.y, 1.999f - validate_prev.y );
			step.set_analog_forward_delta( dx );
			step.set_analog_left_delta( dy );
			setup_prev.x += dx;
			setup_prev.y += dy;
			validate_prev.x += dx;
			validate_prev.y += dy;
			return { setup_prev.x, setup_prev.y };
		}

		[[nodiscard]] float ideal_strafe_angle( float speed, float dt, float wishspeed, float air_accel,
												float air_max_wishspeed, float friction )
		{
			if ( speed < 1.0f )
			{
				return 15.0f;
			}

			const auto capped_wishspeed = std::fmin( wishspeed, air_max_wishspeed );
			const auto accel_speed = wishspeed * air_accel * friction * dt;
			const auto cos_theta = std::clamp( std::fmax( 0.0f, capped_wishspeed - accel_speed ) / speed, -1.0f, 1.0f );
			return std::fmax( std::acos( cos_theta ) * ( 180.0f / std::numbers::pi_v<float> ), 1.0f );
		}

		[[nodiscard]] float compute_wish_yaw( float vel_x, float vel_y, float target_yaw, float dt, bool side_switch,
											  float wishspeed, float air_accel, float air_max_wishspeed, float friction )
		{
			const auto speed = std::sqrt( vel_x * vel_x + vel_y * vel_y );
			const auto theta = ideal_strafe_angle( speed, dt, wishspeed, air_accel, air_max_wishspeed, friction );

			if ( speed < 15.0f )
			{
				return target_yaw;
			}

			const auto vel_angle = std::atan2( vel_y, vel_x ) * ( 180.0f / std::numbers::pi_v<float> );
			auto vel_delta = target_yaw - vel_angle;
			math::helpers::normalize_angle( vel_delta );

			float yaw;
			if ( std::abs( vel_delta ) > 2.0f )
			{
				yaw = vel_delta > 0.0f ? vel_angle + theta : vel_angle - theta;
			}
			else
			{
				yaw = side_switch ? vel_angle + theta : vel_angle - theta;
			}
			math::helpers::normalize_angle( yaw );
			return yaw;
		}

		void simulate_air_accelerate( float& vel_x, float& vel_y, float wishdir_yaw, float frame_time, float friction,
									  float wishspeed, float air_accel, float air_max_wishspeed )
		{
			const auto yaw_rad = wishdir_yaw * ( std::numbers::pi_v<float> / 180.0f );
			const auto wish_dir_x = std::cos( yaw_rad );
			const auto wish_dir_y = std::sin( yaw_rad );

			const auto capped = std::fmin( wishspeed, air_max_wishspeed );
			const auto dot = vel_x * wish_dir_x + vel_y * wish_dir_y;
			const auto add_speed = capped - dot;

			if ( add_speed <= 0.0f )
			{
				return;
			}

			const auto accel_speed = wishspeed * air_accel * friction * frame_time;
			const auto step = std::fmin( accel_speed, add_speed );

			vel_x += wish_dir_x * step;
			vel_y += wish_dir_y * step;
		}

		[[nodiscard]] float ramp_wish_yaw( const math::vector3& velocity, const math::vector3& normal, float preferred,
										   float target, float dt, float friction, float wishspeed, float accel,
										   float cap )
		{
			constexpr auto radians = std::numbers::pi_v<float> / 180.0f;
			const auto heading = std::atan2( velocity.y, velocity.x ) / radians;
			const float candidates[]{ preferred, 2.0f * heading - preferred, heading + 90.0f, heading - 90.0f, heading,
									  target };
			auto best_yaw = preferred;
			auto best_score = -std::numeric_limits<float>::infinity( );
			for ( const auto yaw : candidates )
			{
				auto predicted = velocity;
				simulate_air_accelerate( predicted.x, predicted.y, yaw, dt, friction, wishspeed, accel, cap );

				const auto into_plane = predicted.dot( normal );
				if ( into_plane < 0.0f )
				{
					predicted -= normal * into_plane;
				}
				const auto directional =
					predicted.x * std::cos( target * radians ) + predicted.y * std::sin( target * radians );
				const auto score = predicted.length_2d( ) + directional * 0.001f;
				if ( score > best_score )
				{
					best_score = score;
					best_yaw = yaw;
				}
			}
			return best_yaw;
		}
	} // namespace

	bool apply_strafe_plan( velocity::game::native_command& command, const velocity::game::command_layout& layout,
							const velocity::game::command_functions& functions, const strafe_plan& plan )
	{
		using namespace velocity::game;
		if ( !command.message.m_base || !plan.handled || !plan.size || plan.size > plan.steps.size( ) )
		{
			return false;
		}
		for ( auto value : { plan.forward, plan.left, plan.angles.x, plan.angles.y, plan.angles.z } )
		{
			if ( !std::isfinite( value ) || std::abs( value ) > 3600 )
			{
				return false;
			}
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		const auto raw = reinterpret_cast<std::uintptr_t>( base.m_viewangles );
		if ( !raw || memory::safe_read<std::uintptr_t>( raw ) != layout.angles_vtable )
		{
			return false;
		}
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}
		if ( !replace_command_steps( base, layout, functions, 0x618, 0x78,
									 std::span{ plan.steps.data( ), plan.size } ) )
		{
			return false;
		}
		base.set_forwardmove( plan.forward );
		base.set_leftmove( plan.left );
		auto* angles = base.mutable_viewangles( );
		angles->set_x( plan.angles.x );
		angles->set_y( plan.angles.y );
		angles->set_z( plan.angles.z );

		// Keep input history synchronized when yaw optimization adjusts viewangles.
		const auto history_count = command.message.input_history_size( );
		if ( history_count > 0 && history_count <= 64 && repeated_valid( command.message.m_input_history ) )
		{
			for ( int i = 0; i < history_count; ++i )
			{
				auto* entry = command.message.mutable_input_history( i );
				if ( entry && entry->m_view_angles &&
					 proto::impl_ptr<proto::msg_qangle>( entry->m_view_angles ) )
				{
					auto* history_angles = entry->mutable_view_angles( );
					history_angles->set_x( plan.angles.x );
					history_angles->set_y( plan.angles.y );
					history_angles->set_z( plan.angles.z );
				}
			}
		}

		const auto before = command.buttons.value;
		command.buttons.value = command_direction_buttons( before, plan.forward, plan.left );
		command.buttons.changed |= ( before ^ command.buttons.value ) & 0x618;
		command.buttons.scroll &= ~std::uint64_t( 0x618 );
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;
		return true;
	}

	bool valid_strafe_context( const strafe_context& ctx )
	{
		for ( auto value : { ctx.max_speed, ctx.air_acceleration, ctx.air_max_wishspeed, ctx.gravity,
							 ctx.stamina_recovery, ctx.pre.surface_friction, ctx.pre.stamina } )
		{
			if ( !std::isfinite( value ) || value < 0 || value > 100000 )
			{
				return false;
			}
		}
		for ( auto value :
			  { ctx.pre.last_movement_impulses.x, ctx.pre.last_movement_impulses.y, ctx.pre.last_movement_impulses.z } )
		{
			if ( std::abs( value ) > 450 )
			{
				return false;
			}
		}
		for ( const auto& angles : { ctx.physical_angles, ctx.command_angles } )
		{
			for ( auto value : { angles.x, angles.y, angles.z } )
			{
				if ( std::abs( value ) > 3600 )
				{
					return false;
				}
			}
		}
		// Movement convars are runtime-discovered and custom servers can use
		// values well above stock weapon speeds. Keep the same validated
		// finite range used by the other physics inputs instead of rejecting
		// high-speed configs outright.
		if ( ctx.max_speed <= 0 || ctx.max_speed > 100000 )
		{
			return false;
		}
		for ( const auto& v :
			  { ctx.pre.networked_velocity, ctx.pre.last_movement_impulses, ctx.physical_angles, ctx.command_angles } )
		{
			for ( auto value : { v.x, v.y, v.z } )
			{
				if ( !std::isfinite( value ) || std::abs( value ) > 1048576 )
				{
					return false;
				}
			}
		}
		for ( auto value : { ctx.forward, ctx.left } )
		{
			if ( !std::isfinite( value ) || std::abs( value ) > 450 )
			{
				return false;
			}
		}
		if ( ctx.contact )
		{
			const auto& c = *ctx.contact;
			if ( !std::isfinite( c.fraction ) || c.fraction < 0 || c.fraction > 1 )
			{
				return false;
			}
			for ( const auto& v : { c.normal, c.velocity } )
			{
				for ( auto value : { v.x, v.y, v.z } )
				{
					if ( !std::isfinite( value ) || std::abs( value ) > 1048576 )
					{
						return false;
					}
				}
			}
			if ( c.normal.length_sqr( ) > 1.01f )
			{
				return false;
			}
		}
		return true;
	}

	void airstrafe::analog_path( strafe_plan& plan, const strafe_context& ctx )
	{
		const auto buttons = ctx.buttons;
		if ( buttons & cstypes::command_buttons::in_sprint )
		{
			return;
		}

		this->check_button( buttons, cstypes::command_buttons::in_moveleft );
		this->check_button( buttons, cstypes::command_buttons::in_moveright );
		this->check_button( buttons, cstypes::command_buttons::in_forward );
		this->check_button( buttons, cstypes::command_buttons::in_back );
		this->m_last_buttons = buttons;

		auto intent = movement_from_buttons( this->m_last_pressed );
		if ( intent.x == 0.0f && intent.y == 0.0f && !ctx.wants_stop )
		{
			if ( ctx.fully_directional )
			{
				return;
			}
			intent.x = 1.0f;
		}

		const auto& pre = ctx.pre;
		const auto air_accel = ctx.air_acceleration;
		const auto air_cap = ctx.air_max_wishspeed;
		constexpr auto radians = std::numbers::pi_v<float> / 180.0f;
		constexpr auto dt = ( 1.f / 64.f ) / static_cast<float>( k_max_subticks );
		const auto desired_yaw = ctx.physical_angles.y + std::atan2( intent.y, intent.x ) / radians;

		math::vector3 forward{ }, left{ };
		math::helpers::angle_vectors_2d( plan.angles.y, forward, left );
		if ( std::cos( plan.angles.x * radians ) < 0.0f )
		{
			forward *= -1.0f;
		}

		auto velocity = pre.networked_velocity;
		auto stamina = pre.stamina;
		const auto contact = ctx.contact;
		const auto landing =
			contact && !contact->sliding_uphill ? std::optional<float>{ contact->fraction } : std::nullopt;
		bool ramp_active = false;
		auto validate_prev = pre.last_movement_impulses;
		auto setup_prev = pre.has_setup_impulses ? pre.setup_impulses : validate_prev;
		auto injected = 0;

		for ( auto i = 0; i < k_max_subticks; ++i )
		{
			if ( contact && contact->sliding_uphill && !ramp_active &&
				 static_cast<float>( i + 1 ) / k_max_subticks >= contact->fraction )
			{
				const auto air_gain =
					math::vector3{ velocity.x - pre.networked_velocity.x, velocity.y - pre.networked_velocity.y, 0.0f };
				velocity = contact->velocity + air_gain;
				if ( velocity.dot( contact->normal ) < 0.0f )
				{
					velocity -= contact->normal * velocity.dot( contact->normal );
				}
				ramp_active = true;
			}

			const auto max_speed = stamina_scaled_wishspeed( ctx.max_speed, stamina );
			const auto accel = std::fmax( 0.0f, air_accel * max_speed * pre.surface_friction * dt );
			const auto cap = std::fmin( max_speed, air_cap );
			stamina = std::fmax( 0.0f, stamina - dt * ctx.stamina_recovery );

			auto wish_yaw = desired_yaw;
			const auto speed = velocity.length_2d( );
			if ( ctx.wants_stop )
			{
				if ( speed <= 0.5f )
				{
					const auto step = plan.acquire( );
					if ( !step )
					{
						break;
					}
					step->set_when( static_cast<float>( i ) / static_cast<float>( k_max_subticks ) );
					emit_bounded_impulse_delta( *step, setup_prev, validate_prev, { 0.0f, 0.0f } );
					++injected;
					continue;
				}
				wish_yaw = std::atan2( -velocity.y, -velocity.x ) / radians;
			}
			else if ( speed > cap && speed > 0.001f )
			{
				const auto velocity_yaw = std::atan2( velocity.y, velocity.x ) / radians;
				auto delta = desired_yaw - velocity_yaw;
				math::helpers::normalize_angle( delta );
				const auto theta =
					std::acos( std::clamp( std::fmax( 0.0f, cap - accel ) / speed, -1.0f, 1.0f ) ) / radians;
				const auto side = std::abs( delta ) > 2.0f ? ( delta > 0.0f ? 1.0f : -1.0f )
														   : ( ( this->m_substep_counter & 1 ) ? 1.0f : -1.0f );
				wish_yaw = velocity_yaw + side * theta;
			}

			if ( !ctx.wants_stop && landing && static_cast<float>( i + 1 ) / k_max_subticks >= *landing &&
				 speed > 0.001f )
			{
				wish_yaw = std::atan2( velocity.y, velocity.x ) / radians;
			}
			if ( !ctx.wants_stop && ramp_active )
			{
				wish_yaw = ramp_wish_yaw( velocity, contact->normal, wish_yaw, desired_yaw, dt, pre.surface_friction,
										  max_speed, air_accel, air_cap );
			}

			const math::vector3 wish{ std::cos( wish_yaw * radians ), std::sin( wish_yaw * radians ), 0.0f };
			const auto move_scale = ctx.wants_stop ? std::clamp( speed / std::max( max_speed, 1.0f ), 0.0f, 1.0f ) : 1.0f;
			const math::vector3 move{ forward.dot( wish ) * move_scale, left.dot( wish ) * move_scale, 0.0f };
			const auto step = plan.acquire( );
			if ( !step )
			{
				break;
			}
			step->set_when( static_cast<float>( i ) / static_cast<float>( k_max_subticks ) );
			const auto actual = emit_bounded_impulse_delta( *step, setup_prev, validate_prev, { move.x, move.y } );
			const auto actual_wish = forward * actual.x + left * actual.y;
			const auto actual_len = actual_wish.length_2d( );
			if ( actual_len > 0.0001f )
			{
				const auto wish_dir = actual_wish / actual_len;
				const auto step_wishspeed = max_speed * std::fmin( actual_len, 1.0f );
				const auto step_cap = std::fmin( step_wishspeed, air_cap );
				const auto step_accel = std::fmax( 0.0f, air_accel * step_wishspeed * pre.surface_friction * dt );
				const auto gain = std::fmin( step_accel, std::fmax( 0.0f, step_cap - velocity.dot( wish_dir ) ) );
				velocity += wish_dir * gain;
			}
			if ( ramp_active && velocity.dot( contact->normal ) < 0.0f )
			{
				velocity -= contact->normal * velocity.dot( contact->normal );
			}
			++injected;
		}

		if ( injected > 0 )
		{
			plan.forward = std::clamp( setup_prev.x, -1.0f, 1.0f );
			plan.left = std::clamp( setup_prev.y, -1.0f, 1.0f );
			// On sv_quantize_movement_input 1, snap discrete WASD + compensate the <=22.5 deg residual
			// into silent yaw so the server's quantized wishdir still matches the exact analog strafe vector.
			if ( ctx.quantized && ( std::abs( plan.forward ) > 0.05f || std::abs( plan.left ) > 0.05f ) )
			{
				const float desired_local = std::atan2( plan.left, plan.forward ) * ( 180.0f / std::numbers::pi_v<float> );
				const float snapped_local = std::round( desired_local / 45.0f ) * 45.0f;
				float residual = desired_local - snapped_local;
				math::helpers::normalize_angle( residual );
				const float rad = snapped_local * ( std::numbers::pi_v<float> / 180.0f );
				const float qf = std::abs( std::cos( rad ) ) > 0.35f ? ( std::cos( rad ) > 0.0f ? 1.0f : -1.0f ) : 0.0f;
				const float ql = std::abs( std::sin( rad ) ) > 0.35f ? ( std::sin( rad ) > 0.0f ? 1.0f : -1.0f ) : 0.0f;
				plan.forward = qf;
				plan.left = ql;
				if ( std::isfinite( residual ) && std::abs( residual ) <= 23.0f &&
					 !( ctx.buttons & cstypes::command_buttons::in_use ) )
				{
					plan.angles.y += residual;
					math::helpers::normalize_angle( plan.angles.y );
				}
			}
			plan.end_velocity = velocity;
			plan.has_end_velocity = true;
			plan.end_impulse = setup_prev;
			plan.handled = true;
			++this->m_substep_counter;
		}
	}

	void airstrafe::quantized_path( strafe_plan& plan, const strafe_context& ctx )
	{
		const auto current_buttons = ctx.buttons;
		if ( current_buttons & static_cast<std::uintptr_t>( cstypes::command_buttons::in_sprint ) )
		{
			return;
		}

		this->check_button( current_buttons, cstypes::command_buttons::in_moveleft );
		this->check_button( current_buttons, cstypes::command_buttons::in_moveright );
		this->check_button( current_buttons, cstypes::command_buttons::in_forward );
		this->check_button( current_buttons, cstypes::command_buttons::in_back );
		this->m_last_buttons = current_buttons;

		const auto& prestate = ctx.pre;
		const auto velocity = prestate.networked_velocity;
		const auto command_yaw = plan.angles.y;

		auto player_move = movement_from_buttons( this->m_last_pressed );
		if ( player_move.x == 0.0f && player_move.y == 0.0f )
		{
			if ( ctx.fully_directional )
			{
				return;
			}
			player_move.x = 1.0f;
		}

		const auto sv_airaccelerate = ctx.air_acceleration;
		const auto sv_air_max_wishspeed = ctx.air_max_wishspeed;
		const auto surface_friction = prestate.surface_friction;
		const auto validate_base = prestate.last_movement_impulses;
		const auto setup_base = prestate.has_setup_impulses ? prestate.setup_impulses : validate_base;

		const auto contact = ctx.contact;
		const auto landing =
			contact && !contact->sliding_uphill ? std::optional<float>{ contact->fraction } : std::nullopt;
		const auto ordinary_landing = !ctx.auto_bunnyhopping;
		bool ramp_active = false;

		const auto intent_yaw_offset =
			std::atan2( player_move.y, player_move.x ) * ( 180.0f / std::numbers::pi_v<float> );
		auto target_yaw = ctx.physical_angles.y + intent_yaw_offset;
		math::helpers::normalize_angle( target_yaw );

		if ( !ctx.subtick_angles )
		{
			constexpr auto radians = std::numbers::pi_v<float> / 180.0f;
			constexpr auto dt = ( 1.f / 64.f ) / static_cast<float>( k_max_subticks );

			const auto pitch_scale = std::cos( plan.angles.x * radians ) < 0.0f ? -1.0f : 1.0f;
			const math::vector3 target{ std::cos( target_yaw * radians ), std::sin( target_yaw * radians ), 0.0f };
			constexpr math::vector2 directions[]{ { 0.0f, 0.0f },  { 1.0f, 0.0f },	{ -1.0f, 0.0f },
												  { 0.0f, 1.0f },  { 0.0f, -1.0f }, { 1.0f, 1.0f },
												  { 1.0f, -1.0f }, { -1.0f, 1.0f }, { -1.0f, -1.0f } };

			// Without sv_subtick_movement_view_angles, silent basis alignment keeps
			// one of the 8 discrete WASD directions pointed at the optimal accel
			// angle on any server (low or high sv_airaccelerate) within +-22.5 deg.
			const auto adaptive_yaw = !( contact && !contact->sliding_uphill ) &&
									  std::isfinite( command_yaw ) && std::isfinite( pitch_scale ) &&
									  !( current_buttons & cstypes::command_buttons::in_use );
			struct fixed_plan {
				std::array<math::vector2, k_max_subticks> moves{ };
				std::array<math::vector3, k_max_subticks> velocities{ };
			};
			const auto steering_score = [ & ]( const math::vector3& predicted ) {
				const auto progress = predicted.dot( target );
				const auto sideways = predicted.x * -target.y + predicted.y * target.x;

				return predicted.length_2d( ) * .5f + progress -
					   0.5f * sideways * sideways /
						   std::fmax( 1.0f, std::fmax( 2.0f * sv_air_max_wishspeed,
													   4.0f * std::fmax( std::abs( progress ),
																		 predicted.length_2d( ) * 0.5f ) ) );
			};
			const auto solve = [ & ]( float yaw ) {
				if ( adaptive_yaw )
				{
					math::helpers::normalize_angle( yaw );
				}
				fixed_plan result;
				math::vector3 forward{ }, left{ };
				math::helpers::angle_vectors_2d( yaw, forward, left );
				forward *= pitch_scale;
				auto simulated = velocity;
				auto stamina = prestate.stamina;
				bool on_ramp = false;
				for ( auto i = 0; i < k_max_subticks; ++i )
				{
					const auto interval_end = static_cast<float>( i + 1 ) / k_max_subticks;
					if ( contact && contact->sliding_uphill && !on_ramp && interval_end >= contact->fraction )
					{
						const auto gain = math::vector3{ simulated.x - velocity.x, simulated.y - velocity.y, 0.0f };
						simulated = contact->velocity + gain;
						if ( simulated.dot( contact->normal ) < 0.0f )
						{
							simulated -= contact->normal * simulated.dot( contact->normal );
						}
						on_ramp = true;
					}
					const auto slice_wishspeed = stamina_scaled_wishspeed( ctx.max_speed, stamina );
					stamina = std::fmax( 0.0f, stamina - dt * ctx.stamina_recovery );

					const auto on_landing = landing && interval_end >= *landing;
					const auto heading = simulated.length_2d( ) > 0.001f
											 ? math::vector3{ simulated.x, simulated.y, 0.0f }.normalized( )
											 : target;
					auto best_move = directions[ 0 ];
					auto best_velocity = simulated;
					auto best_score = -std::numeric_limits<float>::infinity( );
					for ( const auto& raw_candidate : directions )
					{
						const math::vector2 candidate{
							std::clamp( raw_candidate.x, setup_base.x - validate_base.x - 1.999f,
										setup_base.x - validate_base.x + 1.999f ),
							std::clamp( raw_candidate.y, setup_base.y - validate_base.y - 1.999f,
										setup_base.y - validate_base.y + 1.999f ) };
						auto wish = forward * candidate.x + left * candidate.y;
						const auto magnitude = wish.length_2d( );
						if ( magnitude > 0.0001f )
						{
							wish /= magnitude;
						}
						auto predicted = simulated;
						if ( magnitude > 0.0001f )
						{
							simulate_air_accelerate( predicted.x, predicted.y, std::atan2( wish.y, wish.x ) / radians,
													 dt, surface_friction,
													 slice_wishspeed * std::fmin( magnitude, 1.0f ), sv_airaccelerate,
													 sv_air_max_wishspeed );
						}
						if ( on_ramp && predicted.dot( contact->normal ) < 0.0f )
						{
							predicted -= contact->normal * predicted.dot( contact->normal );
						}
						if ( !adaptive_yaw && !ctx.fixed_antiaim && !on_landing &&
							 predicted.length_2d( ) + 1.5f < simulated.length_2d( ) )
						{
							continue;
						}
						if ( adaptive_yaw && !on_landing && !on_ramp &&
							 simulated.length_2d( ) >= sv_air_max_wishspeed &&
							 predicted.length_2d( ) + 1.5f < simulated.length_2d( ) )
						{
							continue;
						}

						const auto score = on_landing								 ? wish.dot( heading )
										   : ( adaptive_yaw || ctx.fixed_antiaim ) ? steering_score( predicted )
																				   : predicted.length_2d( ) +
																						 predicted.dot( target ) * 0.001f;

						if ( score > best_score + ( adaptive_yaw ? 0.001f : 0.0f ) )
						{
							best_score = score;
							best_move = candidate;
							best_velocity = predicted;
						}
					}
					result.moves[ i ] = best_move;
					result.velocities[ i ] = best_velocity;
					simulated = best_velocity;
				}
				return result;
			};

			auto selected_yaw = command_yaw;
			auto selected = solve( selected_yaw );
			if ( adaptive_yaw )
			{
				struct yaw_candidate {
					float yaw, score;
				};
				std::array<yaw_candidate, 25> storage{ };
				std::size_t candidate_count = 0;

				const auto nearest_basis = [ & ]( float yaw ) {
					auto delta = yaw - command_yaw;
					math::helpers::normalize_angle( delta );
					yaw = command_yaw + std::remainder( delta, 45.0f );
					math::helpers::normalize_angle( yaw );
					return yaw;
				};
				const auto add_candidate = [ & ]( float yaw ) {
					yaw = nearest_basis( yaw );
					for ( const auto& candidate : std::span{ storage.data( ), candidate_count } )
					{
						auto delta = yaw - candidate.yaw;
						math::helpers::normalize_angle( delta );
						if ( std::abs( delta ) < .01f )
						{
							return;
						}
					}
					if ( candidate_count >= storage.size( ) )
					{
						return;
					}
					storage[ candidate_count++ ] = { yaw, steering_score( solve( yaw ).velocities.back( ) ) };
				};

				add_candidate( command_yaw );
				const auto speed = velocity.length_2d( );
				const auto heading = std::atan2( velocity.y, velocity.x ) / radians;
				const auto base_wishspeed = stamina_scaled_wishspeed( ctx.max_speed, prestate.stamina );
				for ( const auto& direction : directions )
				{
					const auto x = pitch_scale * direction.x, y = direction.y;
					const auto magnitude = std::sqrt( x * x + y * y );
					if ( magnitude < .0001f )
					{
						continue;
					}
					const auto effective_wishspeed = base_wishspeed * std::fmin( magnitude, 1.f );
					const auto preferred = compute_wish_yaw( velocity.x, velocity.y, target_yaw, dt,
															 ( this->m_substep_counter & 1 ) != 0, effective_wishspeed,
															 sv_airaccelerate, sv_air_max_wishspeed, surface_friction );
					const auto offset = std::atan2( y, x ) / radians;
					add_candidate( preferred - offset );
					if ( speed >= 15.f )
					{
						add_candidate( 2.f * heading - preferred - offset );
					}
					add_candidate( target_yaw - offset );
				}

				const auto original_score = storage.front( ).score;
				auto best_score = original_score;
				for ( const auto& candidate : std::span{ storage.data( ), candidate_count } )
				{
					best_score = std::fmax( best_score, candidate.score );
				}
				const auto threshold = best_score - std::fmax( .001f, ( best_score - original_score ) * .01f );
				auto anchor = command_yaw;
				auto smallest_delta = std::numeric_limits<float>::infinity( );
				for ( const auto& candidate : std::span{ storage.data( ), candidate_count } )
				{
					if ( candidate.score < threshold )
					{
						continue;
					}
					auto delta = candidate.yaw - command_yaw;
					math::helpers::normalize_angle( delta );
					if ( std::abs( delta ) >= smallest_delta )
					{
						continue;
					}
					smallest_delta = std::abs( delta );
					anchor = candidate.yaw;
				}
				selected_yaw = anchor;
				selected = solve( anchor );

				constexpr float deviations[]{ 0.f,	-.125f, .125f, -.25f, .25f, -.5f, .5f,
											  -1.f, 1.f,	-2.f,  2.f,	  -3.f, 3.f };
				std::array<fixed_plan, std::size( deviations )> plans;
				std::array<float, std::size( deviations )> scores;
				const auto baseline = steering_score( selected.velocities.back( ) );
				auto best = baseline;
				for ( std::size_t i = 0; i < std::size( deviations ); ++i )
				{
					plans[ i ] = solve( nearest_basis( anchor + deviations[ i ] ) );
					scores[ i ] = steering_score( plans[ i ].velocities.back( ) );
					best = std::fmax( best, scores[ i ] );
				}
				const auto required = best - std::fmax( .001f, ( best - baseline ) * .01f );
				if ( baseline < required )
				{
					for ( std::size_t i = 0; i < std::size( deviations ); ++i )
					{
						if ( scores[ i ] < required )
						{
							continue;
						}
						selected_yaw = nearest_basis( anchor + deviations[ i ] );
						math::helpers::normalize_angle( selected_yaw );
						selected = plans[ i ];
						break;
					}
				}
			}

			auto validate_prev = validate_base;
			auto setup_prev = setup_base;
			auto simulated = velocity;

			auto injected = 0;
			for ( auto i = 0; i < k_max_subticks; ++i )
			{
				const auto& best_move = selected.moves[ i ];
				const auto step = plan.acquire( );
				if ( !step )
				{
					break;
				}
				step->set_when( static_cast<float>( i ) / k_max_subticks );
				step->set_button( 0 );
				step->set_pressed( false );
				emit_bounded_impulse_delta( *step, setup_prev, validate_prev, best_move );
				simulated = selected.velocities[ i ];

				++injected;
			}
			if ( injected == 0 )
			{
				return;
			}

			const auto yaw_delta = std::remainder( selected_yaw - command_yaw, 360.f );
			if ( std::abs( yaw_delta ) > 1e-4f )
			{
				plan.angles.y = selected_yaw;
				plan.fixed_yaw_delta = yaw_delta;
			}
			plan.forward = std::clamp( setup_prev.x, -1.0f, 1.0f );
			plan.left = std::clamp( setup_prev.y, -1.0f, 1.0f );
			plan.end_velocity = simulated;
			plan.has_end_velocity = true;
			plan.end_impulse = setup_prev;
			plan.handled = true;
			++this->m_substep_counter;
			return;
		}

		constexpr auto endpoint = 63.0f / 64.0f;

		const auto initial = plan.acquire( );
		if ( !initial || plan.size >= plan.steps.size( ) )
		{
			return;
		}
		initial->set_when( 0.0f );
		initial->set_button( 0 );
		initial->set_pressed( false );
		auto validate_prev = validate_base;
		auto setup_prev = setup_base;
		initial->set_pitch_delta( 0.0f );
		initial->set_yaw_delta( 0.0f );
		plan.forward = 0.0f;
		plan.left = 0.0f;

		auto acc_yaw = command_yaw;
		auto sim_vx = velocity.x;
		auto sim_vy = velocity.y;
		auto sim_vz = velocity.z;
		auto stamina = prestate.stamina;
		auto interval_start = 0.0f;

		auto lateral_input = 1.0f;
		auto terminal_when = endpoint;

		float interval_ends[ k_max_subticks + 1 ]{ };
		auto interval_count = 0;
		auto previous_end = 0.0f;
		for ( auto i = 0; i < k_max_subticks; ++i )
		{
			const auto end =
				i == k_max_subticks - 1 ? endpoint : static_cast<float>( i + 1 ) / static_cast<float>( k_max_subticks );
			if ( ordinary_landing && landing && *landing > previous_end && *landing < end )
			{
				interval_ends[ interval_count++ ] = *landing;
			}
			interval_ends[ interval_count++ ] = end;
			previous_end = end;
		}
		for ( auto i = 0; i < interval_count; ++i )
		{
			const auto interval_end = interval_ends[ i ];
			const auto sub_frame = ( interval_end - interval_start ) * ( 1.f / 64.f );
			if ( contact && contact->sliding_uphill && !ramp_active && interval_end >= contact->fraction )
			{
				const auto air_gain = math::vector3{ sim_vx - velocity.x, sim_vy - velocity.y, 0.0f };
				auto projected = contact->velocity + air_gain;
				if ( projected.dot( contact->normal ) < 0.0f )
				{
					projected -= contact->normal * projected.dot( contact->normal );
				}
				sim_vx = projected.x;
				sim_vy = projected.y;
				sim_vz = projected.z;
				ramp_active = true;
			}

			const auto slice_wishspeed = stamina_scaled_wishspeed( ctx.max_speed, stamina );
			stamina = std::fmax( 0.0f, stamina - sub_frame * ctx.stamina_recovery );

			const auto entry_side = ( this->m_substep_counter & 1 ) == 0;
			auto wishdir_yaw = compute_wish_yaw( sim_vx, sim_vy, target_yaw, sub_frame, entry_side, slice_wishspeed,
												 sv_airaccelerate, sv_air_max_wishspeed, surface_friction );
			// Apply Fatality/NL-style smoothness (0% = instant snap, 100% = ultra-smooth curve)
			const float smooth_pct = std::clamp( settings::g_movement.airstrafe_smoothness.value, 0.0f, 100.0f ) * 0.01f;
			if ( smooth_pct > 0.01f && std::hypot( sim_vx, sim_vy ) > 20.0f )
			{
				const float vel_yaw = std::atan2( sim_vy, sim_vx ) * ( 180.0f / std::numbers::pi_v<float> );
				float delta = wishdir_yaw - vel_yaw;
				math::helpers::normalize_angle( delta );
				// Dampen aggressive turn spikes while preserving optimal acceleration angle
				const float blend = 1.0f - smooth_pct * 0.45f;
				wishdir_yaw = vel_yaw + delta * blend;
				math::helpers::normalize_angle( wishdir_yaw );
			}
			if ( landing && ( ordinary_landing ? interval_start >= *landing : interval_end >= *landing ) )
			{
				wishdir_yaw = std::atan2( sim_vy, sim_vx ) * ( 180.0f / std::numbers::pi_v<float> );
			}
			if ( ramp_active && settings::g_movement.airstrafe_ramp_slide.value )
			{
				const float ramp_yaw = ramp_wish_yaw( { sim_vx, sim_vy, sim_vz }, contact->normal, wishdir_yaw, target_yaw,
													  sub_frame, surface_friction, slice_wishspeed, sv_airaccelerate,
													  sv_air_max_wishspeed );
				const float r_str = std::clamp( settings::g_movement.airstrafe_ramp_strength.value, 10.0f, 100.0f ) * 0.01f;
				float r_delta = ramp_yaw - wishdir_yaw;
				math::helpers::normalize_angle( r_delta );
				wishdir_yaw = wishdir_yaw + r_delta * r_str;
				math::helpers::normalize_angle( wishdir_yaw );
			}

			if ( i == 0 )
			{
				auto left_delta = wishdir_yaw - 90.0f - command_yaw;
				auto right_delta = wishdir_yaw + 90.0f - command_yaw;
				math::helpers::normalize_angle( left_delta );
				math::helpers::normalize_angle( right_delta );
				lateral_input = std::abs( left_delta ) <= std::abs( right_delta ) ? 1.0f : -1.0f;
				emit_bounded_impulse_delta( *initial, setup_prev, validate_prev, { 0.0f, lateral_input } );
			}
			auto target_view_yaw = wishdir_yaw - lateral_input * 90.0f;
			math::helpers::normalize_angle( target_view_yaw );
			auto yaw_delta = target_view_yaw - acc_yaw;
			math::helpers::normalize_angle( yaw_delta );

			proto::subtick_move_step* step = nullptr;
			if ( ctx.fixed_antiaim )
			{
				if ( i == 0 )
				{
					step = initial;
				}
				else if ( plan.size + 1 < plan.steps.size( ) )
				{
					step = plan.acquire( );
				}
			}
			else
			{
				const bool is_last = ( i == interval_count - 1 );
				if ( is_last || plan.size + 1 < plan.steps.size( ) )
				{
					step = plan.acquire( );
					if ( step && is_last )
					{
						const math::vector2 end_move = player_move;
						emit_bounded_impulse_delta( *step, setup_prev, validate_prev, end_move );
					}
				}
			}
			if ( !step )
			{
				terminal_when = interval_start;
				break;
			}
			step->set_when( ctx.fixed_antiaim ? interval_start : interval_end );
			step->set_button( 0 );
			step->set_pressed( false );
			step->set_pitch_delta( 0.0f );
			step->set_yaw_delta( yaw_delta );
			acc_yaw = target_view_yaw;
			simulate_air_accelerate( sim_vx, sim_vy, wishdir_yaw, sub_frame, surface_friction, slice_wishspeed,
									 sv_airaccelerate, sv_air_max_wishspeed );
			if ( ramp_active )
			{
				auto projected = math::vector3{ sim_vx, sim_vy, sim_vz };
				if ( projected.dot( contact->normal ) < 0.0f )
				{
					projected -= contact->normal * projected.dot( contact->normal );
				}
				sim_vx = projected.x;
				sim_vy = projected.y;
				sim_vz = projected.z;
			}
			interval_start = interval_end;
		}
		if ( ctx.fixed_antiaim || terminal_when != endpoint )
		{
			const auto terminal = plan.acquire( );
			if ( !terminal )
			{
				return;
			}
			terminal->set_when( terminal_when );
			terminal->set_button( 0 );
			terminal->set_pressed( false );
			const math::vector2 end_move = player_move;
			emit_bounded_impulse_delta( *terminal, setup_prev, validate_prev, end_move );
			terminal->set_pitch_delta( 0.0f );
			terminal->set_yaw_delta( 0.0f );
		}
		plan.forward = std::clamp( setup_prev.x, -1.0f, 1.0f );
		plan.left = std::clamp( setup_prev.y, -1.0f, 1.0f );
		plan.end_velocity = { sim_vx, sim_vy, sim_vz };
		plan.has_end_velocity = true;
		plan.end_impulse = setup_prev;
		plan.handled = true;
		++this->m_substep_counter;
	}

	void airstrafe::check_button( std::uintptr_t current_buttons, std::uintptr_t button )
	{
		constexpr auto moveleft = static_cast<std::uintptr_t>( cstypes::command_buttons::in_moveleft );
		constexpr auto moveright = static_cast<std::uintptr_t>( cstypes::command_buttons::in_moveright );
		constexpr auto forward = static_cast<std::uintptr_t>( cstypes::command_buttons::in_forward );
		constexpr auto back = static_cast<std::uintptr_t>( cstypes::command_buttons::in_back );

		if ( current_buttons & button &&
			 ( !( this->m_last_buttons & button ) || ( button & moveleft && !( this->m_last_pressed & moveright ) ) ||
			   ( button & moveright && !( this->m_last_pressed & moveleft ) ) ||
			   ( button & forward && !( this->m_last_pressed & back ) ) ||
			   ( button & back && !( this->m_last_pressed & forward ) ) ) )
		{
			if ( button & moveleft )
			{
				this->m_last_pressed &= ~moveright;
			}
			else if ( button & moveright )
			{
				this->m_last_pressed &= ~moveleft;
			}
			else if ( button & forward )
			{
				this->m_last_pressed &= ~back;
			}
			else if ( button & back )
			{
				this->m_last_pressed &= ~forward;
			}

			this->m_last_pressed |= button;
		}
		else if ( !( current_buttons & button ) )
		{
			this->m_last_pressed &= ~button;
		}
	}

	math::vector2 airstrafe::movement_from_buttons( std::uintptr_t pressed )
	{
		auto forward_move{ 0.0f };
		auto left_move{ 0.0f };

		if ( pressed & cstypes::command_buttons::in_forward )
		{
			forward_move = 1.0f;
		}
		else if ( pressed & cstypes::command_buttons::in_back )
		{
			forward_move = -1.0f;
		}

		if ( pressed & cstypes::command_buttons::in_moveleft )
		{
			left_move = 1.0f;
		}
		else if ( pressed & cstypes::command_buttons::in_moveright )
		{
			left_move = -1.0f;
		}

		return { forward_move, left_move };
	}

	std::optional<strafe_plan> airstrafe::on_create_move( const strafe_context& ctx )
	{
		if ( !valid_strafe_context( ctx ) || !ctx.airstrafe_enabled || ctx.camera_action || ctx.firing ||
			 ctx.assist_active || ( ctx.pre.flags & 1 ) )
		{
			return { };
		}

		strafe_plan plan;
		plan.forward = ctx.forward;
		plan.left = ctx.left;
		plan.angles = ctx.command_angles;

		if ( ctx.quantized && !settings::g_movement.airstrafe_analog_quantized.value )
		{
			const auto attacks =
				ctx.buttons & ( cstypes::command_buttons::in_attack | cstypes::command_buttons::in_second_attack );
			if ( ctx.throwing || ( !ctx.grenade && attacks ) || ctx.wants_stop )
			{
				return { };
			}
			quantized_path( plan, ctx );
		}
		else
		{
			analog_path( plan, ctx );
		}
		return plan.handled ? std::optional{ plan } : std::nullopt;
	}
} // namespace features::movement
