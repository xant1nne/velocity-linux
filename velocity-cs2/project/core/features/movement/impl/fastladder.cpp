
// ================================================================================
// --------------------------------------------------
// * Telegram Bot: @imguisource_bot
// * ImGui Source: t.me/ImGui_Source_FIXNEY
// * shit src 🧨: t.me/il2cpp_src
// --------------------------------------------------
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <utilities/cstypes.hpp>
#include <cmath>

namespace features::movement {
	bool fastladder::on_create_move( velocity::game::native_command& command,
									 const velocity::game::command_layout& layout,
									 const velocity::game::command_functions& functions,
									 velocity::game::command_frame& frame )
	{
		using namespace velocity::game;
		if ( !command.message.m_base || !std::isfinite( frame.forward ) || !std::isfinite( frame.left ) ||
			 !std::isfinite( frame.angles.x ) || !std::isfinite( frame.angles.y ) ||
			 std::abs( frame.angles.x ) > 3600 || std::abs( frame.angles.y ) > 3600 ||
			 ( frame.forward == 0 && frame.left == 0 ) )
		{
			return false;
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		const auto raw_angles = reinterpret_cast<std::uintptr_t>( base.m_viewangles );
		if ( !raw_angles || memory::safe_read<std::uintptr_t>( raw_angles ) != layout.angles_vtable )
		{
			return false;
		}
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}
		const bool going_up = std::abs( frame.forward ) > .01f ? frame.forward > 0 : frame.angles.x < 0;
		auto modified = frame.angles;
		modified.x = 89;
		modified.y += going_up ? -90.f : 90.f;
		modified.z = 0;
		math::helpers::normalize_angles( modified );
		const math::vector2 wanted{ -1, going_up ? 1.f : -1.f };
		if ( !set_command_movement( base, layout, wanted ) )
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
		auto* angles = base.mutable_viewangles( );
		angles->set_x( modified.x );
		angles->set_y( modified.y );
		angles->set_z( 0 );
		base.m_has_bits.bits[ 0 ] |= 2;
		frame.angles = modified;
		frame.forward = base.m_forwardmove;
		frame.left = base.m_leftmove;
		frame.protobuf_buttons = command.buttons.value;
		frame.protobuf_changed = command.buttons.changed;
		frame.protobuf_scroll = command.buttons.scroll;
		return true;
	}
} // namespace features::movement
