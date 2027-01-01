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
		struct strafe_intervals {
			std::array<float, k_max_subticks + 1> ends{};
			int count{};
		};
		[[nodiscard]] strafe_intervals intervals_for_contact( std::optional<float> contact, float endpoint = 1.f )
		{
			strafe_intervals result;
			float previous = 0.f;
			for ( int i = 0; i < k_max_subticks; ++i )
			{
				const float end = i == k_max_subticks - 1 ? endpoint : float(i + 1) / k_max_subticks;
				if ( contact && *contact > previous && *contact < end ) result.ends[result.count++] = *contact;
				result.ends[result.count++] = end;
				previous = end;
			}
			return result;
		}

		[[nodiscard]] float stamina_scaled_wishspeed( float base_max_speed, float stamina, float duck_amount )
		{
			// Reference: supplied dump, 0x2cd420 and 0x2cd860.
			const auto stamina_scale = movement_resources{stamina}.speed_scale();
			const auto duck_scale=1.f-.66f*std::clamp(duck_amount,0.f,1.f);
			return base_max_speed*stamina_scale*duck_scale;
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
										   float target, float dt, float gravity, float friction, float wishspeed,
										   float accel, float cap )
		{
			constexpr auto radians = std::numbers::pi_v<float> / 180.0f;
			const float n_xy = std::hypot( normal.x, normal.y );
			const float into_ramp = n_xy > 1e-4f ? std::atan2( -normal.y, -normal.x ) / radians : preferred;
			const float speed_2d = velocity.length_2d( );
			const float heading = speed_2d > 1.0f ? std::atan2( velocity.y, velocity.x ) / radians : target;
			const float theta = ideal_strafe_angle( speed_2d, dt, wishspeed, accel, cap, friction );
			const float yaw_plus = heading + theta;
			const float yaw_minus = heading - theta;
			const float into_plus = -( std::cos( yaw_plus * radians ) * normal.x + std::sin( yaw_plus * radians ) * normal.y );
			const float into_minus = -( std::cos( yaw_minus * radians ) * normal.x + std::sin( yaw_minus * radians ) * normal.y );
			const float optimal_into = into_plus >= into_minus ? yaw_plus : yaw_minus;

			const float candidates[]{
				optimal_into, into_ramp, into_ramp + 8.0f, into_ramp - 8.0f, into_ramp + 20.0f, into_ramp - 20.0f,
				heading + 90.0f, heading - 90.0f, preferred, target
			};
			auto best_yaw = into_ramp;
			auto best_score = -std::numeric_limits<float>::infinity( );
			for ( const auto yaw : candidates )
			{
				const float wx = std::cos( yaw * radians );
				const float wy = std::sin( yaw * radians );
				const float wish_into = n_xy > 1e-4f ? -( wx * normal.x + wy * normal.y ) / n_xy : 0.0f;
				auto predicted = velocity;
				simulate_air_accelerate( predicted.x, predicted.y, yaw, dt, friction, wishspeed, accel, cap );
				predicted.z -= gravity * dt;

				const auto into_plane = predicted.dot( normal );
				const bool on_plane = into_plane < 0.0f;
				if ( on_plane )
				{
					predicted -= normal * into_plane;
				}
				const auto directional =
					predicted.x * std::cos( target * radians ) + predicted.y * std::sin( target * radians );
				const float speed_3d = std::sqrt( predicted.x * predicted.x + predicted.y * predicted.y +
												  predicted.z * predicted.z );
				// Prioritize staying pressed onto the ramp plane (on_plane + wish_into > 0)
				// and maximizing 3D speed along the ramp rather than flying off in 2D.
				const float score = speed_3d + ( on_plane ? 1.5f : -6.0f ) + std::clamp( wish_into, -1.0f, 1.0f ) * 0.75f +
									directional * 0.001f;
				if ( score > best_score )
				{
					best_score = score;
					best_yaw = yaw;
				}
			}
			math::helpers::normalize_angle( best_yaw );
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
		if (!std::isfinite(ctx.duck_amount) || ctx.duck_amount<0.f || ctx.duck_amount>1.f) return false;
		if (ctx.pre.has_setup_impulses && (!std::isfinite(ctx.pre.setup_impulses.x) || !std::isfinite(ctx.pre.setup_impulses.y) ||
			std::abs(ctx.pre.setup_impulses.x)>1.999f || std::abs(ctx.pre.setup_impulses.y)>1.999f)) return false;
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

		const bool ramp_slide_on_contact =
			ctx.contact && ctx.contact->sliding_uphill && settings::g_movement.airstrafe_ramp_slide.value;
		auto intent = movement_from_buttons( this->m_last_pressed );
		if ( intent.x == 0.0f && intent.y == 0.0f && !ctx.wants_stop )
		{
			if ( ctx.fully_directional && !ramp_slide_on_contact )
			{
				return;
			}
			intent.x = 1.0f;
		}

		const auto& pre = ctx.pre;
		const auto air_accel = ctx.air_acceleration;
		const auto air_cap = ctx.air_max_wishspeed;
		constexpr auto radians = std::numbers::pi_v<float> / 180.0f;
		auto desired_yaw = ctx.physical_angles.y + std::atan2( intent.y, intent.x ) / radians;
		math::helpers::normalize_angle( desired_yaw );
		const float smooth_pct = std::clamp( settings::g_movement.airstrafe_smoothness.value, 1.0f, 100.0f );
		if ( !ramp_slide_on_contact && !ctx.wants_stop && smooth_pct < 99.5f && pre.networked_velocity.length_2d( ) > 20.0f )
		{
			if ( !m_has_smoothed_yaw )
			{
				m_smoothed_yaw = desired_yaw;
				m_has_smoothed_yaw = true;
			}
			else
			{
				float diff = desired_yaw - m_smoothed_yaw;
				math::helpers::normalize_angle( diff );
				const float alpha = std::clamp( smooth_pct * 0.01f, 0.05f, 1.0f );
				m_smoothed_yaw += diff * alpha;
				math::helpers::normalize_angle( m_smoothed_yaw );
				desired_yaw = m_smoothed_yaw;
			}
		}
		else
		{
			m_smoothed_yaw = desired_yaw;
			m_has_smoothed_yaw = true;
		}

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

		const auto intervals = intervals_for_contact(contact ? std::optional{contact->fraction} : std::nullopt);
		for ( auto i = 0; i < intervals.count; ++i )
		{
			const float interval_start = i ? intervals.ends[i - 1] : 0.f;
			const float interval_end = intervals.ends[i];
			const float dt = (interval_end - interval_start) / 64.f;
			if ( contact && contact->sliding_uphill && !ramp_active &&
				 interval_start >= contact->fraction )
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

			const auto max_speed = stamina_scaled_wishspeed( ctx.max_speed, stamina, ctx.duck_amount );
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
					step->set_when( interval_start );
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
				// Keep one side for the command instead of reversing every interval.
				const auto side = std::abs( delta ) > 2.0f ? ( delta > 0.0f ? 1.0f : -1.0f )
														   : ( this->m_substep_counter % 2 ? 1.0f : -1.0f );
				wish_yaw = velocity_yaw + side * theta;
			}

			if ( !ctx.wants_stop && landing && interval_end >= *landing &&
				 speed > 0.001f )
			{
				wish_yaw = std::atan2( velocity.y, velocity.x ) / radians;
			}
			if ( !ctx.wants_stop && ramp_active && settings::g_movement.airstrafe_ramp_slide.value )
			{
				const float ramp_yaw = ramp_wish_yaw( velocity, contact->normal, wish_yaw, desired_yaw, dt, ctx.gravity,
													  pre.surface_friction, max_speed, air_accel, air_cap );
				const float r_str = std::clamp( settings::g_movement.airstrafe_ramp_strength.value, 10.0f, 100.0f ) * 0.01f;
				float r_delta = ramp_yaw - wish_yaw;
				math::helpers::normalize_angle( r_delta );
				wish_yaw = wish_yaw + r_delta * r_str;
				math::helpers::normalize_angle( wish_yaw );
			}

			const math::vector3 wish{ std::cos( wish_yaw * radians ), std::sin( wish_yaw * radians ), 0.0f };
			const auto brake_budget=air_accel*max_speed*pre.surface_friction*dt;
			const auto move_scale = ctx.wants_stop ? (brake_budget>0.f ? std::clamp(speed/brake_budget,0.f,1.f) : 0.f) : 1.f;
			const math::vector3 move{ forward.dot( wish ) * move_scale, left.dot( wish ) * move_scale, 0.0f };
			const auto step = plan.acquire( );
			if ( !step )
			{
				break;
			}
			step->set_when( interval_start );
			const auto actual = emit_bounded_impulse_delta( *step, setup_prev, validate_prev, { move.x, move.y } );
			const auto actual_wish = forward * actual.x + left * actual.y;
			const auto actual_len = actual_wish.length_2d( );
			if ( actual_len > 0.0001f )
			{
				const auto wish_dir = actual_wish / actual_len;
				const auto step_wishspeed = max_speed * std::fmin( actual_len, 1.0f );
				const auto step_cap = std::fmin( step_wishspeed, air_cap );
				const auto air_time=landing && !ctx.auto_bunnyhopping
					? std::clamp((*landing-interval_start)*(1.f/64.f),0.f,dt) : dt;
				const auto step_accel = std::fmax( 0.0f, air_accel * step_wishspeed * pre.surface_friction * air_time );
				const auto gain = std::fmin( step_accel, std::fmax( 0.0f, step_cap - velocity.dot( wish_dir ) ) );
				velocity += wish_dir * gain;
			}
			if (landing && !ctx.auto_bunnyhopping && interval_end>=*landing) velocity.z=contact->velocity.z;
			if ( ramp_active && settings::g_movement.airstrafe_ramp_slide.value ) velocity.z -= ctx.gravity * dt;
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

		const auto& prestate = ctx.pre;
		const auto velocity = prestate.networked_velocity;
		const auto command_yaw = plan.angles.y;

		const bool ramp_slide_on_contact =
			ctx.contact && ctx.contact->sliding_uphill && settings::g_movement.airstrafe_ramp_slide.value;
		auto player_move = movement_from_buttons( this->m_last_pressed );
		if ( player_move.x == 0.0f && player_move.y == 0.0f )
		{
			if ( ctx.fully_directional && !ramp_slide_on_contact )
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
		const float smooth_pct = std::clamp( settings::g_movement.airstrafe_smoothness.value, 1.0f, 100.0f );
		if ( !ramp_slide_on_contact && smooth_pct < 99.5f && velocity.length_2d( ) > 20.0f )
		{
			if ( !m_has_smoothed_yaw )
			{
				m_smoothed_yaw = target_yaw;
				m_has_smoothed_yaw = true;
			}
			else
			{
				float diff = target_yaw - m_smoothed_yaw;
				math::helpers::normalize_angle( diff );
				const float alpha = std::clamp( smooth_pct * 0.01f, 0.05f, 1.0f );
				m_smoothed_yaw += diff * alpha;
				math::helpers::normalize_angle( m_smoothed_yaw );
				target_yaw = m_smoothed_yaw;
			}
		}
		else
		{
			m_smoothed_yaw = target_yaw;
			m_has_smoothed_yaw = true;
		}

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
			const auto adaptive_yaw = !ctx.fixed_antiaim && !( contact && !contact->sliding_uphill ) &&
									  std::isfinite( command_yaw ) && std::isfinite( pitch_scale ) &&
									  !( current_buttons & cstypes::command_buttons::in_use );
			struct fixed_plan {
				std::array<math::vector2, k_max_subticks + 1> moves{ };
				std::array<math::vector3, k_max_subticks + 1> velocities{ };
			};
			const auto intervals = intervals_for_contact(contact ? std::optional{contact->fraction} : std::nullopt);
			const auto steering_score = [ & ]( const math::vector3& predicted ) {
				const auto progress = predicted.dot( target );
				const auto sideways = predicted.x * -target.y + predicted.y * target.x;

				return predicted.length_2d( ) * .5f + progress -
					   0.5f * sideways * sideways /
						   std::fmax( 1.0f, std::fmax( 2.0f * sv_air_max_wishspeed,
													   4.0f * std::fmax( std::abs( progress ),
																		 predicted.length_2d( ) * 0.5f ) ) );
			};
			const auto ramp_slide_enabled = settings::g_movement.airstrafe_ramp_slide.value;
			const auto ramp_strength =
				std::clamp( settings::g_movement.airstrafe_ramp_strength.value, 10.0f, 100.0f ) * 0.01f;
			const auto ramp_n_xy = contact && contact->sliding_uphill
				? std::hypot( contact->normal.x, contact->normal.y ) : 0.0f;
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
				for ( auto i = 0; i < intervals.count; ++i )
				{
					const float interval_start = i ? intervals.ends[i - 1] : 0.f;
					const float interval_end = intervals.ends[i];
					const float slice_time = (interval_end - interval_start) / 64.f;
					if ( contact && contact->sliding_uphill && !on_ramp && interval_start >= contact->fraction )
					{
						const auto gain = math::vector3{ simulated.x - velocity.x, simulated.y - velocity.y, 0.0f };
						simulated = contact->velocity + gain;
						if ( simulated.dot( contact->normal ) < 0.0f )
						{
							simulated -= contact->normal * simulated.dot( contact->normal );
						}
						on_ramp = true;
					}
					const auto slice_wishspeed = stamina_scaled_wishspeed( ctx.max_speed, stamina, ctx.duck_amount );
					stamina = std::fmax( 0.0f, stamina - slice_time * ctx.stamina_recovery );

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
													 landing && ordinary_landing ? std::clamp((*landing-interval_start)*(1.f/64.f),0.f,slice_time) : slice_time, surface_friction,
													 slice_wishspeed * std::fmin( magnitude, 1.0f ), sv_airaccelerate,
													 sv_air_max_wishspeed );
						}
						bool stayed_on_ramp = false;
						if ( on_ramp )
						{
							if ( ramp_slide_enabled ) predicted.z -= ctx.gravity * slice_time;
							const auto into_plane = predicted.dot( contact->normal );
							if ( into_plane < 0.0f )
							{
								predicted -= contact->normal * into_plane;
								stayed_on_ramp = true;
							}
						}
						if ( !adaptive_yaw && !ctx.fixed_antiaim && !on_landing && !( on_ramp && ramp_slide_enabled ) &&
							 predicted.length_2d( ) < simulated.length_2d( ) )
						{
							continue;
						}
						if ( adaptive_yaw && !on_landing && !on_ramp &&
							 simulated.length_2d( ) >= sv_air_max_wishspeed &&
							 predicted.length_2d( ) + 0.001f < simulated.length_2d( ) )
						{
							continue;
						}

						float score;
						if ( on_landing )
						{
							score = wish.dot( heading );
						}
						else if ( on_ramp && ramp_slide_enabled )
						{
							const float wish_into = ( magnitude > 0.0001f && ramp_n_xy > 1e-4f )
								? -( wish.x * contact->normal.x + wish.y * contact->normal.y ) / ramp_n_xy
								: -0.5f;
							const float speed_3d = std::sqrt( predicted.x * predicted.x + predicted.y * predicted.y +
															  predicted.z * predicted.z );
							const float surf_score = speed_3d + ( stayed_on_ramp ? 1.5f : -6.0f ) +
													 std::clamp( wish_into, -1.0f, 1.0f ) * 0.75f +
													 predicted.dot( target ) * 0.001f;
							const float normal_score = ( adaptive_yaw || ctx.fixed_antiaim )
								? steering_score( predicted )
								: predicted.length_2d( ) + predicted.dot( target ) * 0.001f;
							score = normal_score * ( 1.0f - ramp_strength ) + surf_score * ramp_strength;
						}
						else
						{
							score = ( adaptive_yaw || ctx.fixed_antiaim )
								? steering_score( predicted )
								: predicted.length_2d( ) + predicted.dot( target ) * 0.001f;
						}

						if ( score > best_score + ( adaptive_yaw ? 0.001f : 0.0f ) )
						{
							best_score = score;
							best_move = candidate;
							best_velocity = predicted;
						}
					}
					if (on_landing && ordinary_landing) best_velocity.z=contact->velocity.z;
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
				const auto heading = std::atan2(velocity.y, velocity.x) / radians;
				const auto wishspeed = stamina_scaled_wishspeed(ctx.max_speed, prestate.stamina, ctx.duck_amount);
				const auto preferred = compute_wish_yaw(velocity.x, velocity.y, target_yaw, dt,
					(m_substep_counter & 1) != 0, wishspeed, sv_airaccelerate, sv_air_max_wishspeed, surface_friction);
				const bool surfing = contact && contact->sliding_uphill && ramp_slide_enabled;
				const float into_ramp = surfing && ramp_n_xy > 1e-4f
					? std::atan2( -contact->normal.y, -contact->normal.x ) / radians
					: preferred;
				const float ramp_yaw = surfing
					? ramp_wish_yaw( velocity, contact->normal, preferred, target_yaw, dt, ctx.gravity,
									 surface_friction, wishspeed, sv_airaccelerate, sv_air_max_wishspeed )
					: preferred;
				const auto eval_plan = [ & ]( const fixed_plan& fp ) {
					if ( !surfing ) return steering_score( fp.velocities[intervals.count - 1] );
					const auto& v = fp.velocities[intervals.count - 1];
					const float speed_3d = std::sqrt( v.x * v.x + v.y * v.y + v.z * v.z );
					const float surf_s = speed_3d + v.dot( target ) * 0.001f;
					return steering_score( v ) * ( 1.0f - ramp_strength ) + surf_s * ramp_strength;
				};
				const float candidates[]{ preferred, 2.f * heading - preferred, target_yaw, ramp_yaw, into_ramp };
				auto best_score = eval_plan( selected );
				for (const auto wish_yaw : candidates)
				{
					const auto yaw = command_yaw + std::remainder(wish_yaw - command_yaw, 45.f);
					const auto candidate = solve(yaw);
					const auto score = eval_plan( candidate );
					if (score > best_score + .001f)
					{
						best_score = score;
						selected_yaw = yaw;
						selected = candidate;
					}
				}
			}

			auto validate_prev = validate_base;
			auto setup_prev = setup_base;
			auto simulated = velocity;

			auto injected = 0;
			for ( auto i = 0; i < intervals.count; ++i )
			{
				const auto& best_move = selected.moves[ i ];
				const auto step = plan.acquire( );
				if ( !step )
				{
					break;
				}
				step->set_when( i ? intervals.ends[i - 1] : 0.f );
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

		const auto intervals = intervals_for_contact(contact && (ordinary_landing || contact->sliding_uphill)
			? std::optional{contact->fraction} : std::nullopt, endpoint);
		for ( auto i = 0; i < intervals.count; ++i )
		{
			const auto interval_end = intervals.ends[ i ];
			const auto sub_frame = ( interval_end - interval_start ) * ( 1.f / 64.f );
			if ( contact && contact->sliding_uphill && !ramp_active &&
				 interval_start >= contact->fraction )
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

			const auto slice_wishspeed = stamina_scaled_wishspeed( ctx.max_speed, stamina, ctx.duck_amount );
			stamina = std::fmax( 0.0f, stamina - sub_frame * ctx.stamina_recovery );

			const auto entry_side = ( this->m_substep_counter % 2 ) == 0;
			auto wishdir_yaw = compute_wish_yaw( sim_vx, sim_vy, target_yaw, sub_frame, entry_side, slice_wishspeed,
												 sv_airaccelerate, sv_air_max_wishspeed, surface_friction );
			if ( landing && ( ordinary_landing ? interval_start >= *landing : interval_end >= *landing ) )
			{
				wishdir_yaw = std::atan2( sim_vy, sim_vx ) * ( 180.0f / std::numbers::pi_v<float> );
			}
			if ( ramp_active && settings::g_movement.airstrafe_ramp_slide.value )
			{
				const float ramp_yaw = ramp_wish_yaw( { sim_vx, sim_vy, sim_vz }, contact->normal, wishdir_yaw, target_yaw,
													  sub_frame, ctx.gravity, surface_friction, slice_wishspeed,
													  sv_airaccelerate, sv_air_max_wishspeed );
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

			const auto step = i == 0 ? initial : plan.acquire();
			if ( !step )
			{
				terminal_when = interval_start;
				break;
			}
			step->set_when( interval_start );
			step->set_button( 0 );
			step->set_pressed( false );
			step->set_pitch_delta( 0.0f );
			step->set_yaw_delta( yaw_delta );
			acc_yaw = target_view_yaw;
			const auto air_time=landing && ordinary_landing
				? std::clamp((*landing-interval_start)*(1.f/64.f),0.f,sub_frame) : sub_frame;
			simulate_air_accelerate( sim_vx, sim_vy, wishdir_yaw, air_time, surface_friction, slice_wishspeed,
									 sv_airaccelerate, sv_air_max_wishspeed );
			if ( ramp_active )
			{
				auto projected = math::vector3{ sim_vx, sim_vy, sim_vz };
				if ( settings::g_movement.airstrafe_ramp_slide.value ) projected.z -= ctx.gravity * sub_frame;
				if ( projected.dot( contact->normal ) < 0.0f )
				{
					projected -= contact->normal * projected.dot( contact->normal );
				}
				sim_vx = projected.x;
				sim_vy = projected.y;
				sim_vz = projected.z;
			}
			if (landing && ordinary_landing && interval_end>=*landing) sim_vz=contact->velocity.z;
			interval_start = interval_end;
		}
		if ( plan.size < plan.steps.size() )
		{
			const auto terminal = plan.acquire( );
			if ( !terminal )
			{
				return;
			}
			terminal->set_when( terminal_when );
			terminal->set_button( 0 );
			terminal->set_pressed( false );
			const math::vector2 end_move = landing || ramp_active
				? math::vector2{ 0.0f, lateral_input } : math::vector2{ 0.0f, 0.0f };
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
		if ( !valid_strafe_context( ctx ) ) return {};
		// Remove released keys before resolving either member of an opposing pair.
		// Otherwise releasing D while A remains held loses A for one command.
		m_last_pressed &= ctx.buttons;
		check_button(ctx.buttons, cstypes::command_buttons::in_moveleft);
		check_button(ctx.buttons, cstypes::command_buttons::in_moveright);
		check_button(ctx.buttons, cstypes::command_buttons::in_forward);
		check_button(ctx.buttons, cstypes::command_buttons::in_back);
		m_last_buttons = ctx.buttons;
		if ( !ctx.airstrafe_enabled || ctx.camera_action || ctx.firing ||
			 ctx.assist_active || ( ctx.pre.flags & 1 ) )
		{
			m_has_smoothed_yaw = false;
			return { };
		}

		strafe_plan plan;
		plan.forward = ctx.forward;
		plan.left = ctx.left;
		plan.angles = ctx.command_angles;

		if ( ctx.quantized )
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
