
// ================================================================================
// Origin: @imguisource_bot
// Community:
//  - ImGui Source: @ImGui_Source_FIXNEY
//  - shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace features::movement {
	bool edgebug::on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, int mode, int passes, bool include_jump, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context )
	{
		using namespace velocity::game;
		const auto finite = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
		};
		if ( !command.message.m_base || !query || !finite( path.origin ) || !finite( path.velocity ) ||
			 !finite( path.mins ) || !finite( path.maxs ) || path.mins.x > path.maxs.x || path.mins.y > path.maxs.y ||
			 path.mins.z > path.maxs.z || path.velocity.z > 0 || !std::isfinite( path.gravity ) || path.gravity < 0 ||
			 !std::isfinite( path.standable_normal ) || path.standable_normal < 0 || path.standable_normal > 1 )
		{
			return false;
		}
		mode = std::clamp( mode, 0, 4 );
		passes = std::clamp( passes, 1, 5 );
		const bool holding_jump = ( physical_buttons & 2 ) != 0;
		const bool holding_duck = ( physical_buttons & 4 ) != 0;
		const auto speed = std::hypot( path.velocity.x, path.velocity.y );
		if ( !std::isfinite( speed ) || ( mode == 2 && holding_jump ) || ( mode == 3 && speed <= 15 ) ||
			 ( mode == 4 && ( speed <= 25 || path.velocity.z >= -100 ) ) )
		{
			return false;
		}
		const auto trace = [ & ]( const math::vector3& start, const math::vector3& end ) {
			auto result = query( start, end, path.mins, path.maxs, context );
			if ( !result || result->all_solid || !std::isfinite( result->fraction ) || result->fraction < 0 ||
				 result->fraction > 1 || !finite( result->end ) || !finite( result->normal ) ||
				 result->normal.length_sqr( ) > 1.01f )
			{
				return std::optional<trace_result>{ };
			}
			return result;
		};
		auto end = path.origin + path.velocity * ( 1.f / 64.f );
		end.z -= .5f * path.gravity / ( 64.f * 64.f ) + 2.f;
		const auto result = trace( path.origin, end );
		if ( !result || result->fraction <= 0 || result->fraction >= 1 || result->normal.z < path.standable_normal ||
			 ( result->normal.z < .98f &&
			   path.velocity.x * result->normal.x + path.velocity.y * result->normal.y < 0 ) )
		{
			return false;
		}
		const math::vector2 perp =
			speed > .01f ? math::vector2{ -path.velocity.y / speed, path.velocity.x / speed } : math::vector2{ 1, 0 };
		const auto distance = std::max( 14.f, std::max( std::abs( path.maxs.x ), std::abs( path.maxs.y ) ) * 1.25f );
		bool support[ 2 ]{ };
		for ( int side = 0; side < 2; ++side )
		{
			auto start = result->end;
			const auto sign = side == 0 ? -1.f : 1.f;
			start.x += perp.x * distance * sign;
			start.y += perp.y * distance * sign;
			start.z += 2;
			auto bottom = start;
			bottom.z -= 6;
			const auto ground = trace( start, bottom );
			if ( !ground )
			{
				return false;
			}
			support[ side ] = ground->fraction > 0 && ground->fraction < 1 && ground->normal.z >= path.standable_normal;
		}
		if ( support[ 0 ] && support[ 1 ] )
		{
			return false;
		}
		const auto when = std::clamp( result->fraction, .001f, .99f );
		const auto segment = when / float( passes );
		std::array<proto::subtick_move_step, 12> steps{ };
		std::size_t count = 0;
		const auto add = [ & ]( std::uint64_t button, bool pressed, float at ) {
			auto& step = steps[ count++ ];
			step.set_button( button );
			step.set_pressed( pressed );
			step.set_when( at );
		};
		for ( int pass = 0; pass < passes; ++pass )
		{
			add( 4, true, segment * float( pass ) );
			add( 4, pass == passes - 1 && holding_duck, segment * float( pass + 1 ) );
		}
		if ( include_jump && holding_jump )
		{
			add( 2, false, 0.f );
			add( 2, true, when );
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		const std::uint64_t mask = include_jump && holding_jump ? 6 : 4;
		if ( !buttons || !replace_command_steps( base, layout, functions, mask, 0, std::span{ steps.data( ), count } ) )
		{
			return false;
		}

		command.buttons.value = ( command.buttons.value & ~mask ) | ( physical_buttons & mask );
		command.buttons.changed |= mask;
		command.buttons.scroll &= ~mask;
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		return true;
	}
} // namespace features::movement
