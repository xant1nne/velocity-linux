
// ================================================================================
// TG Links: bot=t.me/imguisource_bot main=t.me/ImGui_Source_FIXNEY extra=t.me/il2cpp_src
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <array>
#include <cmath>

namespace features::movement {
	bool edgejump::on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, contact_trace query, std::uintptr_t context )
	{
		using namespace velocity::game;
		const auto finite = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
		};
		if ( !command.message.m_base || !query || !finite( path.origin ) || !finite( path.velocity ) ||
			 !finite( path.mins ) || !finite( path.maxs ) || path.mins.x > path.maxs.x || path.mins.y > path.maxs.y ||
			 path.mins.z > path.maxs.z || !std::isfinite( path.standable_normal ) || path.standable_normal < 0 ||
			 path.standable_normal > 1 )
		{
			return false;
		}
		const auto speed = std::hypot( path.velocity.x, path.velocity.y );
		if ( !std::isfinite( speed ) || speed < 1 )
		{
			return false;
		}
		const auto trace = [ & ]( int ticks, float lateral, float depth ) -> std::optional<trace_result> {
			auto start = path.origin;
			start.x += path.velocity.x * ( float( ticks ) / 64.f ) - path.velocity.y / speed * lateral;
			start.y += path.velocity.y * ( float( ticks ) / 64.f ) + path.velocity.x / speed * lateral;
			start.z += 2;
			auto end = start;
			end.z = path.origin.z - depth;
			auto result = query( start, end, path.mins, path.maxs, context );
			if ( !result || result->all_solid || !std::isfinite( result->fraction ) || result->fraction < 0 ||
				 result->fraction > 1 || !finite( result->end ) || !finite( result->normal ) ||
				 result->normal.length_sqr( ) > 1.01f )
			{
				return { };
			}
			return result;
		};
		const auto current = trace( 0, 0, 4 ), next = trace( 1, 0, 4 );
		if ( !current || !next || current->fraction >= 1 || current->normal.z < path.standable_normal ||
			 ( next->fraction < 1 && next->normal.z >= path.standable_normal ) )
		{
			return false;
		}
		for ( const float lateral : { 0.f, 7.f, -7.f, 14.f, -14.f, 22.f, -22.f, 34.f, -34.f } )
		{
			const auto result = trace( 1, lateral, 110 );
			if ( !result )
			{
				return false;
			}
			if ( result->fraction >= 1 || result->normal.z < path.standable_normal )
			{
				continue;
			}
			const auto step_down = path.origin.z - result->end.z;
			if ( step_down >= .12f && step_down <= 48.f )
			{
				return false;
			}
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}
		std::array<proto::subtick_move_step, 2> steps{ };
		steps[ 0 ].set_button( 2 );
		steps[ 0 ].set_pressed( false );
		steps[ 0 ].set_when( 0.f );
		steps[ 1 ].set_button( 2 );
		steps[ 1 ].set_pressed( true );
		steps[ 1 ].set_when( 1.f / 64.f );
		if ( !replace_command_steps( base, layout, functions, 2, 0, steps ) )
		{
			return false;
		}

		command.buttons.value |= 2;
		command.buttons.changed |= 2;
		command.buttons.scroll &= ~std::uint64_t{ 2 };
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		return true;
	}
} // namespace features::movement
