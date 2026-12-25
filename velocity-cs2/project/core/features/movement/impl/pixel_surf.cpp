#include <core/features/movement/movement.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace features::movement {
	bool pixel_surf::on_create_move( velocity::game::native_command& command,
									  const velocity::game::command_layout& layout,
									  const velocity::game::command_functions& functions,
									  const contact_path& path,
									  std::uint64_t physical_buttons,
									  contact_trace query,
									  std::uintptr_t context )
	{
		using namespace velocity::game;
		const auto finite = []( const math::vector3& v ) {
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
		};
		if ( !command.message.m_base || !query || !finite( path.origin ) || !finite( path.velocity ) ||
			 !finite( path.mins ) || !finite( path.maxs ) || path.velocity.z > 12.0f ||
			 !std::isfinite( path.gravity ) || path.gravity < 0.0f )
		{
			return false;
		}

		// Probe 2 ticks ahead downward & slightly into velocity to detect a narrow pixel ledge/seam
		constexpr float dt = 1.0f / 64.0f;
		const math::vector3 step_end{
			path.origin.x + path.velocity.x * dt * 2.0f,
			path.origin.y + path.velocity.y * dt * 2.0f,
			path.origin.z + path.velocity.z * dt * 2.0f - 2.0f * path.gravity * dt * dt - 4.0f
		};
		const auto tr = query( path.origin, step_end, path.mins, path.maxs, context );
		const bool near_pixel = tr && !tr->all_solid && tr->fraction > 0.0f && tr->fraction < 1.0f &&
								finite( tr->normal ) &&
								( ( tr->normal.z >= 0.01f && tr->normal.z < path.standable_normal ) ||
								  ( tr->normal.z >= path.standable_normal && std::abs( path.velocity.z ) <= 28.0f ) );

		// Also keep holding duck if vertical velocity is already arrested mid-air (actively surfing a pixel)
		const bool locked_on_pixel = std::abs( path.velocity.z ) <= 8.5f && path.velocity.z <= 0.5f;
		if ( !near_pixel && !locked_on_pixel )
		{
			return false;
		}

		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}

		// Lock IN_DUCK (4) and zero out stray forward/side drift so the player stays glued to the pixel
		std::array<proto::subtick_move_step, 1> steps{ };
		steps[ 0 ].set_button( 4 );
		steps[ 0 ].set_pressed( true );
		steps[ 0 ].set_when( 0.001f );
		( void )replace_command_steps( base, layout, functions, 4, 0, std::span{ steps.data( ), 1 } );

		command.buttons.value = ( command.buttons.value & ~std::uint64_t{ 2 } ) | 4;
		command.buttons.changed |= 4;
		command.buttons.scroll &= ~std::uint64_t{ 4 };
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		// Dampen movement inputs while actively locked on the pixel so tiny WASD taps don't slip off
		if ( locked_on_pixel && !( physical_buttons & 2 ) )
		{
			base.m_forwardmove = 0.0f;
			base.m_leftmove = 0.0f;
		}
		return true;
	}
} // namespace features::movement
