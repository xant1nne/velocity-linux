#pragma once
#include <core/features/movement/movement.hpp>
#include <algorithm>
#include <cmath>
#include <cfloat>
#include <cstdint>
#include <numbers>

namespace features::movement {
	// Exact CS2 air-movement tick model (TryPlayerMove with 1/32 clip nudge,
	// 1/64 Z-grid rounding + m_flAccumulatedJumpError remainder, split air
	// acceleration, and 2u + quarter-hull ground categorization) plus Solace's
	// whole-key subtick yaw planner (AirPlanner / MakePlan).
	struct air_rules {
		math::vector3 mins{ -16.f, -16.f, 0.f };
		math::vector3 maxs{ 16.f, 16.f, 72.f }; // standing hull
		float gravity{ 800.f };
		float standable_normal{ 0.7f };
		float max_speed{ 250.f };
		float air_wishspeed{ 30.f };
		float air_accelerate{ 12.f };
		int traces{ 0 };
	};

	struct air_player {
		math::vector3 origin{ };
		math::vector3 velocity{ };
		float remainder{ 0.f }; // m_flAccumulatedJumpError
		float friction{ 1.f };
		bool ducked{ false };
		bool on_ground{ false };
		bool touched{ false };
		math::vector3 ground_normal{ };
	};

	struct air_move_plan {
		float yaw{ 0.f };
		float left{ 0.f };     // +1 = IN_MOVELEFT (A), -1 = IN_MOVERIGHT (D), 0 = none
		float cut_turn{ 0.f }; // optional yaw delta at tick cut
	};

	inline bool air_finite( const math::vector3& v ) noexcept
	{
		return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
	}

	inline float air_wrap_yaw( float yaw ) noexcept
	{
		if ( !std::isfinite( yaw ) ) return yaw;
		while ( yaw > 180.f ) yaw -= 360.f;
		while ( yaw < -180.f ) yaw += 360.f;
		return yaw;
	}

	inline void air_snap_axis( float& x, float& y ) noexcept
	{
		if ( std::fabs( x ) < 0.0001f )
		{
			x = 0.f;
			y = y >= 0.f ? 1.f : -1.f;
		}
		else if ( std::fabs( y ) < 0.0001f )
		{
			x = x >= 0.f ? 1.f : -1.f;
			y = 0.f;
		}
	}

	inline float air_grid( float value ) noexcept
	{
		volatile float big = value + 196608.f;
		return big - 196608.f;
	}

	inline float air_friction_of( const air_player& p ) noexcept
	{
		return !p.on_ground && p.velocity.z > 0.f && p.velocity.z <= 140.f ? 0.25f : 1.f;
	}

	inline math::vector3 air_hull_top( const air_rules& world, bool ducked ) noexcept
	{
		return { world.maxs.x, world.maxs.y, ducked ? 54.f : world.maxs.z };
	}

	inline math::vector3 air_end_of( const math::vector3& o, const math::vector3& v, float left, float& remainder ) noexcept
	{
		const float rise = v.z * left + remainder;
		const float grid = air_grid( v.z * left );
		math::vector3 end{ v.x * left + o.x, v.y * left + o.y, 0.f };
		volatile float z = ( rise - grid ) + grid;
		z = z + 196608.f;
		z = z + o.z;
		end.z = z - 196608.f;
		remainder = rise - ( end.z - o.z );
		return end;
	}

	inline math::vector3 air_clip_velocity( const math::vector3& v, const math::vector3& normal ) noexcept
	{
		constexpr float clip = 0.03125f;
		float into = -( v.x * normal.x + v.y * normal.y + v.z * normal.z );
		if ( into <= 0.f ) into = 0.f;
		const float scale = into + clip;
		return { v.x + normal.x * scale, v.y + normal.y * scale, v.z + normal.z * scale };
	}

	inline math::vector3 air_accelerate_split( const air_rules& world, air_player& player,
		float wish_x, float wish_y, float strength, float time ) noexcept
	{
		math::vector3 late{ 0.f, 0.f, 0.f };
		if ( !( strength > 0.f ) ) return late;

		const float speed = strength * world.max_speed;
		const float add = std::min( world.air_wishspeed, speed ) - ( wish_x * player.velocity.x + wish_y * player.velocity.y );
		if ( add > 0.f )
		{
			const float full = speed * world.air_accelerate * player.friction * time;
			const float half = full * 0.5f;
			float now = add;
			if ( half <= add )
			{
				now = half;
				const float rest = full <= add ? half : add - half;
				late = { wish_x * rest, wish_y * rest, 0.f };
			}
			player.velocity.x += wish_x * now;
			player.velocity.y += wish_y * now;
		}
		return late;
	}

	inline void air_try_player_move( air_rules& world, air_player& player, float time,
		contact_trace query, std::uintptr_t context )
	{
		constexpr float clip = 0.03125f;
		const math::vector3 maxs = air_hull_top( world, player.ducked );
		math::vector3& o = player.origin;
		math::vector3& v = player.velocity;
		math::vector3 planes[ 5 ]{ };
		int count = 0;
		float left = time;
		float all = 0.f;
		const math::vector3 primal = v;
		math::vector3 original = v;
		const float size = std::max( 1.f, v.length( ) );
		player.touched = false;

		for ( int bump = 0; bump < 4; ++bump )
		{
			const float speed = v.length( );
			if ( speed == 0.f || !std::isfinite( speed ) ) break;

			math::vector3 end = air_end_of( o, v, left, player.remainder );
			if ( count == 1 )
			{
				end = { end.x + planes[ 0 ].x * clip, end.y + planes[ 0 ].y * clip, end.z + planes[ 0 ].z * clip };
			}

			++world.traces;
			const auto tr = query( o, end, world.mins, maxs, context );
			const bool hit = tr && ( tr->fraction < 1.f || tr->all_solid ) && std::isfinite( tr->fraction );
			const float fraction = hit ? std::clamp( tr->fraction, 0.f, 1.f ) : 1.f;
			float counted = fraction;
			if ( all == 0.f && counted < 1.f && clip <= speed * left && counted * speed * left < clip )
			{
				counted = 0.f;
			}

			if ( clip < counted * size )
			{
				original = v;
				o = fraction >= 1.f
					? end
					: math::vector3{ o.x + ( end.x - o.x ) * fraction, o.y + ( end.y - o.y ) * fraction, o.z + ( end.z - o.z ) * fraction };
				count = 0;
			}

			all += counted;
			if ( counted >= 1.f ) break;

			player.touched = true;
			left -= left * fraction;
			if ( count > 4 || !tr || !air_finite( tr->normal ) )
			{
				v = { 0.f, 0.f, 0.f };
				break;
			}

			planes[ count++ ] = tr->normal;
			if ( count == 1 )
			{
				original = air_clip_velocity( original, planes[ 0 ] );
				v = original;
				continue;
			}

			int i = 0;
			for ( ; i < count; ++i )
			{
				v = air_clip_velocity( original, planes[ i ] );
				int j = 0;
				for ( ; j < count; ++j )
				{
					if ( j != i && v.dot( planes[ j ] ) < 0.f ) break;
				}
				if ( j == count ) break;
			}

			if ( i == count )
			{
				if ( count != 2 )
				{
					v = { 0.f, 0.f, 0.f };
					break;
				}
				math::vector3 crease = planes[ 0 ].cross( planes[ 1 ] );
				const float len = crease.length( );
				if ( len > 0.f ) crease = crease * ( 1.f / len );
				const float along = v.dot( crease );
				v = crease * along;
			}

			if ( v.dot( primal ) <= 0.f )
			{
				v = { 0.f, 0.f, 0.f };
				break;
			}
		}

		if ( all == 0.f && count > 0 )
		{
			v = { 0.f, 0.f, 0.f };
		}
	}

	inline void air_categorize( air_rules& world, air_player& player, contact_trace query, std::uintptr_t context )
	{
		player.on_ground = false;
		if ( player.velocity.z <= 140.f )
		{
			const math::vector3 maxs = air_hull_top( world, player.ducked );
			const math::vector3 end{ player.origin.x, player.origin.y, player.origin.z - 2.f };
			++world.traces;
			if ( const auto tr = query( player.origin, end, world.mins, maxs, context );
				 tr && !tr->all_solid && tr->fraction < 1.f && air_finite( tr->normal ) )
			{
				bool stand = tr->normal.z >= world.standable_normal;
				player.ground_normal = tr->normal;
				for ( int q = 0; q < 4 && !stand; ++q )
				{
					const math::vector3 low{ ( q & 1 ) ? 0.f : world.mins.x, ( q & 2 ) ? 0.f : world.mins.y, world.mins.z };
					const math::vector3 high{ ( q & 1 ) ? maxs.x : 0.f, ( q & 2 ) ? maxs.y : 0.f, maxs.z };
					++world.traces;
					if ( const auto qtr = query( player.origin, end, low, high, context );
						 qtr && !qtr->all_solid && qtr->fraction < 1.f && air_finite( qtr->normal ) &&
						 qtr->normal.z >= world.standable_normal )
					{
						stand = true;
					}
				}
				if ( stand )
				{
					player.on_ground = true;
					player.velocity.z = 0.f;
				}
			}
		}
		player.friction = air_friction_of( player );
	}

	inline void air_free_tick( const air_rules& world, air_player& player, float wish_x, float wish_y, float strength,
		float time = 1.f / 64.f ) noexcept
	{
		const math::vector3 late = air_accelerate_split( world, player, wish_x, wish_y, strength, time );
		const float half = world.gravity * 0.5f * time;
		player.velocity.z -= half;
		player.origin.x += player.velocity.x * time;
		player.origin.y += player.velocity.y * time;
		player.origin.z += player.velocity.z * time + player.remainder;
		player.remainder = 0.f;
		player.velocity.x += late.x;
		player.velocity.y += late.y;
		player.velocity.z -= half;
		player.on_ground = false;
		player.touched = false;
		player.friction = air_friction_of( player );
	}

	inline void air_tick( air_rules& world, air_player& player, float wish_x, float wish_y, float strength,
		contact_trace query, std::uintptr_t context, float time = 1.f / 64.f )
	{
		const math::vector3 late = air_accelerate_split( world, player, wish_x, wish_y, strength, time );
		const float half = world.gravity * 0.5f * time;
		player.velocity.z -= half;
		air_try_player_move( world, player, time, query, context );
		player.velocity.x += late.x;
		player.velocity.y += late.y;
		player.velocity.z -= half;
		air_categorize( world, player, query, context );
	}

	inline bool air_set_duck( air_rules& world, air_player& player, bool duck,
		contact_trace query, std::uintptr_t context )
	{
		if ( duck == player.ducked ) return true;
		math::vector3 origin = player.origin;
		origin.z += duck ? 9.f : -9.f;
		const math::vector3 end{ origin.x, origin.y, origin.z - 0.01f };
		++world.traces;
		const auto tr = query( origin, end, world.mins, air_hull_top( world, duck ), context );
		if ( !tr || tr->all_solid ) return false;
		player.origin = origin;
		player.ducked = duck;
		return true;
	}

	// Build a whole-key (A or D) plan whose lateral direction matches (x, y),
	// picking whichever of +-90 deg yaw is closer to ref_yaw.
	inline air_move_plan air_make_plan( double x, double y, float ref_yaw, float magnitude ) noexcept
	{
		air_move_plan plan{ };
		if ( !( magnitude > 0.f ) )
		{
			plan.yaw = air_wrap_yaw( ref_yaw );
			return plan;
		}
		constexpr double half_pi = 1.5707963267948966;
		const double direction = std::atan2( y, x );
		const double reference = static_cast<double>( ref_yaw ) * 0.017453292519943295;
		const double right = std::cos( ( direction - half_pi ) - reference );
		const double left = std::cos( ( direction + half_pi ) - reference );
		const double degrees = ( left <= right ? direction - half_pi : direction + half_pi ) * 57.29577951308232;
		plan.yaw = air_wrap_yaw( static_cast<float>( degrees ) );
		plan.left = right < left ? -magnitude : magnitude;
		return plan;
	}

	// Finds the whole-key (A/D = +-1) yaw that changes velocity across the wall
	// normal by exactly `target` (> 0 = into the wall).
	struct air_planner {
		float normal_x{ 0.f }, normal_y{ 0.f };
		float along_x{ 0.f }, along_y{ 0.f };
		math::vector3 velocity{ };
		double wish_speed{ 30.0 };
		double accel{ 0.0 };
		float ref_yaw{ 0.f };
		bool nothing_for_zero{ true };

		void wish_at( double angle, bool toward, double& x, double& y ) const noexcept
		{
			const double c = std::cos( angle ) * ( toward ? -1.0 : 1.0 );
			const double s = std::sin( angle );
			x = c * static_cast<double>( normal_x ) + s * static_cast<double>( along_x );
			y = c * static_cast<double>( normal_y ) + s * static_cast<double>( along_y );
		}

		double gain_at( double angle, bool toward ) const noexcept
		{
			double x = 0.0, y = 0.0;
			wish_at( angle, toward, x, y );
			double add = wish_speed - ( static_cast<double>( velocity.x ) * x + static_cast<double>( velocity.y ) * y );
			add = std::min( std::max( add, 0.0 ), accel );
			return std::cos( angle ) * add;
		}

		bool solve( double target, air_move_plan& plan ) const noexcept
		{
			const double wanted = std::fabs( target );
			if ( wanted < 1e-5 )
			{
				if ( nothing_for_zero )
				{
					plan = air_move_plan{ };
					plan.yaw = air_wrap_yaw( ref_yaw );
					return true;
				}
				plan = air_make_plan( along_x, along_y, ref_yaw, 1.f );
				return true;
			}
			const bool toward = target > 0.0;
			if ( gain_at( 0.0, toward ) < wanted ) return false;
			constexpr double half_pi = 1.5707963267948966;
			if ( gain_at( half_pi, toward ) > wanted ) return false;

			double low = 0.0, high = half_pi;
			for ( int i = 0; i < 48; ++i )
			{
				const double mid = 0.5 * ( low + high );
				if ( gain_at( mid, toward ) > wanted ) low = mid;
				else high = mid;
			}
			double x = 0.0, y = 0.0;
			wish_at( high, toward, x, y );
			plan = air_make_plan( x, y, ref_yaw, 1.f );
			return true;
		}
	};

	// Writes a silent whole-key movement plan into `command` via subtick yaw delta
	// (when sv_subtick_movement_view_angles is enabled) or base view yaw fallback
	// so the camera stays untouched while the server sees the exact planned air move.
	inline bool apply_air_move_plan( velocity::game::native_command& command,
		const velocity::game::command_layout& layout,
		const velocity::game::command_functions& functions,
		float view_yaw, const air_move_plan& plan, float cut = 0.f,
		const math::vector3& setup_base = { }, const math::vector3& validate_base = { },
		bool subtick_angles = true )
	{
		using namespace velocity::game;
		if ( !command.message.m_base || !std::isfinite( view_yaw ) || !std::isfinite( plan.yaw ) || !std::isfinite( plan.left ) )
		{
			return false;
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons || !repeated_valid( base.m_subtick_moves ) ) return false;

		constexpr std::uint64_t move_keys = 8ull | 16ull | 512ull | 1024ull;
		math::vector3 setup_prev{
			std::isfinite( setup_base.x ) ? setup_base.x : 0.f,
			std::isfinite( setup_base.y ) ? setup_base.y : 0.f,
			0.f
		};
		math::vector3 validate_prev{
			std::isfinite( validate_base.x ) ? validate_base.x : setup_prev.x,
			std::isfinite( validate_base.y ) ? validate_base.y : setup_prev.y,
			0.f
		};

		const float dx = std::clamp( 0.f - setup_prev.x, -1.999f - validate_prev.x, 1.999f - validate_prev.x );
		const float dy = std::clamp( plan.left - setup_prev.y, -1.999f - validate_prev.y, 1.999f - validate_prev.y );
		setup_prev.x += dx;
		setup_prev.y += dy;
		validate_prev.x += dx;
		validate_prev.y += dy;

		base.set_forwardmove( std::clamp( setup_prev.x, -1.f, 1.f ) );
		base.set_leftmove( std::clamp( setup_prev.y, -1.f, 1.f ) );

		const auto before = command.buttons.value;
		auto next_buttons = before & ~move_keys;
		if ( plan.left > 0.f ) next_buttons |= 512ull;       // IN_MOVELEFT
		else if ( plan.left < 0.f ) next_buttons |= 1024ull; // IN_MOVERIGHT
		command.buttons.value = next_buttons;
		command.buttons.changed |= move_keys & ( next_buttons ^ before );
		command.buttons.scroll &= ~move_keys;

		float delta = subtick_angles ? air_wrap_yaw( plan.yaw - view_yaw ) : 0.f;
		float cut_turn = subtick_angles ? air_wrap_yaw( plan.cut_turn ) : 0.f;
		if ( !subtick_angles && plan.left != 0.f && base.m_viewangles )
		{
			const auto raw_angles = reinterpret_cast<std::uintptr_t>( base.m_viewangles );
			if ( memory::safe_read<std::uintptr_t>( raw_angles ) == layout.angles_vtable )
			{
				if ( auto* angles = base.mutable_viewangles( ) )
				{
					angles->set_y( air_wrap_yaw( plan.yaw ) );
				}
			}
		}

		// Build clean movement steps (matching airstrafe.cpp's subtick convention:
		// step 0 at when=0 sets exact bounded impulse delta + normalized yaw_delta;
		// optional cut step at when=cut turns yaw mid-tick; terminal step at 63/64).
		std::array<proto::subtick_move_step, 3> steps{ };
		int step_count = 0;
		{
			auto& s = steps[ step_count++ ];
			s.set_button( 0 );
			s.set_pressed( false );
			s.set_when( 0.f );
			s.set_analog_forward_delta( dx );
			s.set_analog_left_delta( dy );
			s.set_pitch_delta( 0.f );
			s.set_yaw_delta( delta );
		}
		if ( cut > 0.f && cut < 1.f && std::isfinite( cut_turn ) )
		{
			auto& s = steps[ step_count++ ];
			s.set_button( 0 );
			s.set_pressed( false );
			s.set_when( cut );
			s.set_analog_forward_delta( 0.f );
			s.set_analog_left_delta( plan.left < 0.f ? -2e-6f : 2e-6f );
			s.set_pitch_delta( 0.f );
			s.set_yaw_delta( cut_turn );
		}
		if ( delta != 0.f || ( cut > 0.f && cut < 1.f ) )
		{
			auto& s = steps[ step_count++ ];
			s.set_button( 0 );
			s.set_pressed( false );
			s.set_when( 63.f / 64.f );
			s.set_analog_forward_delta( 0.f );
			s.set_analog_left_delta( 0.f );
			s.set_pitch_delta( 0.f );
			s.set_yaw_delta( 0.f );
		}

		// Strip existing movement/analog steps and insert our exact whole-key steps.
		if ( !replace_command_steps( base, layout, functions, move_keys, 0x78u,
				 std::span{ steps.data( ), static_cast<std::size_t>( step_count ) } ) )
		{
			return false;
		}
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;
		return true;
	}
} // namespace features::movement
