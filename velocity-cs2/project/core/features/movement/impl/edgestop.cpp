
// ================================================================================
// @project     ImGui Source
// @bot         t.me/imguisource_bot
// @channel_1   t.me/ImGui_Source_FIXNEY (ImGui Source)
// @channel_2   t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace features::movement {
	bool edgestop::on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, const stop_physics& physics, const math::vector2& input, float view_yaw, contact_trace query, std::uintptr_t context )
	{
		using namespace velocity::game;
		const auto finite = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
		};
		if ( !command.message.m_base || !query || !finite( path.origin ) || !finite( path.velocity ) ||
			 !finite( path.mins ) || !finite( path.maxs ) || path.mins.x > path.maxs.x || path.mins.y > path.maxs.y ||
			 path.mins.z > path.maxs.z || !std::isfinite( path.standable_normal ) || path.standable_normal < 0 ||
			 path.standable_normal > 1 || !std::isfinite( input.x ) || !std::isfinite( input.y ) ||
			 !std::isfinite( view_yaw ) || !std::isfinite( physics.friction ) || physics.friction < 0 ||
			 !std::isfinite( physics.stop_speed ) || physics.stop_speed < 0 || !std::isfinite( physics.acceleration ) ||
			 physics.acceleration < 0 || !std::isfinite( physics.surface_friction ) || physics.surface_friction < 0 ||
			 !std::isfinite( physics.weapon_speed ) || physics.weapon_speed <= 0 )
		{
			return false;
		}
		const auto speed = std::hypot( path.velocity.x, path.velocity.y );
		if ( !std::isfinite( speed ) )
		{
			return false;
		}
		const auto edge = [ & ]( float x, float y ) -> std::optional<bool> {
			const auto start = math::vector3{ x, y, path.origin.z + 2 };
			const auto end = math::vector3{ x, y, path.origin.z - 4 };
			const auto result = query( start, end, path.mins, path.maxs, context );
			if ( !result || result->all_solid || !std::isfinite( result->fraction ) || result->fraction < 0 ||
				 result->fraction > 1 || !finite( result->normal ) || result->normal.length_sqr( ) > 1.01f )
			{
				return { };
			}
			return result->fraction >= 1 || result->normal.z < path.standable_normal;
		};
		const auto check_edge = [ & ]( int ticks ) {
			return edge( path.origin.x + path.velocity.x * ( float( ticks ) / 64.f ),
						 path.origin.y + path.velocity.y * ( float( ticks ) / 64.f ) );
		};
		const auto at_edge = check_edge( 1 );
		if ( !at_edge )
		{
			return false;
		}
		bool approaching = false;
		if ( !*at_edge && speed > 1 )
		{
			const auto drag =
				physics.friction * physics.surface_friction * std::max( speed, physics.stop_speed ) / 64.f;
			const auto braking = drag + physics.acceleration * physics.weapon_speed * physics.surface_friction / 64.f;
			const auto stopping_ticks = std::ceil( speed / braking );
			if ( !std::isfinite( stopping_ticks ) || stopping_ticks > 256 )
			{
				return false;
			}
			for ( int tick = 2; tick <= std::max( 2, int( stopping_ticks ) ) + 2; ++tick )
			{
				const auto result = check_edge( tick );
				if ( !result )
				{
					return false;
				}
				if ( *result )
				{
					approaching = true;
					break;
				}
			}
		}
		if ( !*at_edge && !approaching )
		{
			return false;
		}
		constexpr auto radians = std::numbers::pi_v<float> / 180.f;
		const auto yaw = view_yaw * radians;
		std::optional<math::vector2> wanted;
		if ( *at_edge )
		{
			const auto wish_x = std::cos( yaw ) * input.x - std::sin( yaw ) * input.y;
			const auto wish_y = std::sin( yaw ) * input.x + std::cos( yaw ) * input.y;
			const auto length = std::hypot( wish_x, wish_y );
			if ( !std::isfinite( length ) )
			{
				return false;
			}
			if ( length > .001f )
			{
				const auto toward =
					edge( path.origin.x + wish_x / length * 4.f, path.origin.y + wish_y / length * 4.f );
				if ( !toward )
				{
					return false;
				}
				if ( *toward )
				{
					const auto rotation = yaw - std::atan2( wish_y, wish_x ) - std::numbers::pi_v<float>;
					wanted = { std::cos( rotation ) * .3f, -std::sin( rotation ) * .3f };
				}
			}
		}
		if ( ( !wanted || speed > 5 ) && ( !*at_edge || speed > 1 ) )
		{
			const auto rotation = yaw - std::atan2( path.velocity.y, path.velocity.x ) - std::numbers::pi_v<float>;
			const auto accel_speed = physics.acceleration * physics.weapon_speed * physics.surface_friction / 64.f;
			const auto move = std::clamp( speed < accel_speed ? speed / physics.weapon_speed : 1.f, 0.f, 1.f );
			wanted = { std::cos( rotation ) * move, -std::sin( rotation ) * move };
		}
		if ( !wanted )
		{
			return false;
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons || !set_command_movement( base, layout, *wanted ) )
		{
			return false;
		}
		const auto before = command.buttons.value;
		command.buttons.value = command_direction_buttons( before, base.m_forwardmove, base.m_leftmove );
		command.buttons.changed |= ( before ^ command.buttons.value ) & 0x618;
		command.buttons.scroll &= ~std::uint64_t( 0x618 );
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		return true;
	}
} // namespace features::movement
