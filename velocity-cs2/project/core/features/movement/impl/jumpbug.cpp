
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace features::movement {
	namespace {
		bool finite( const math::vector3& value )
		{
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
		}

		bool fast_fall( const contact_path& path, float jump_impulse )
		{
			return finite( path.origin ) && finite( path.velocity ) && finite( path.mins ) && finite( path.maxs ) &&
				   path.mins.x <= path.maxs.x && path.mins.y <= path.maxs.y && path.mins.z <= path.maxs.z &&
				   std::isfinite( path.gravity ) && path.gravity >= 0.f && std::isfinite( path.standable_normal ) &&
				   path.standable_normal >= 0.f && path.standable_normal <= 1.f && std::isfinite( jump_impulse ) &&
				   jump_impulse >= 0.f && -path.velocity.z > jump_impulse + path.gravity / 64.f;
		}

		bool flat_contact( const std::optional<velocity::game::trace_result>& contact, float standable_normal )
		{
			return contact && !contact->all_solid && std::isfinite( contact->fraction ) && contact->fraction > 0.f &&
				   contact->fraction < 1.f && finite( contact->normal ) && finite( contact->end ) &&
				   contact->normal.length_sqr( ) <= 1.01f && contact->normal.z >= std::max( .985f, standable_normal );
		}
	}

	bool jumpbug::prepare_crouch( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, float jump_impulse, std::uint64_t physical_buttons, std::uint64_t previous_buttons, contact_trace query, std::uintptr_t context )
	{
		using namespace velocity::game;
		constexpr std::uint64_t jump = 2, duck = 4;
		constexpr float tick = 1.f / 64.f, horizon = 10.f * tick;
		if ( !command.message.m_base || !query || !( physical_buttons & jump ) || ( physical_buttons & duck ) ||
			 !fast_fall( path, jump_impulse ) )
		{
			return false;
		}

		auto end = path.origin + path.velocity * horizon;
		end.z -= .5f * path.gravity * horizon * horizon;
		const auto contact = query( path.origin, end, path.mins, path.maxs, context );
		if ( !flat_contact( contact, path.standable_normal ) )
		{
			return false;
		}

		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}
		std::array<proto::subtick_move_step, 2> steps{ };
		std::size_t size = 0;
		const auto add = [ & ]( std::uint64_t button, bool pressed ) {
			auto& step = steps[ size++ ];
			step.set_button( button );
			step.set_pressed( pressed );
			step.set_when( 0.f );
		};
		if ( previous_buttons & jump )
		{
			add( jump, false );
		}
		if ( !( previous_buttons & duck ) )
		{
			add( duck, true );
		}
		if ( size == 0 )
		{
			add( duck, true );
		}
		if ( !replace_command_steps( base, layout, functions, jump | duck, 0, std::span( steps ).first( size ) ) )
		{
			return false;
		}
		command.buttons.value = ( command.buttons.value & ~jump ) | duck;
		command.buttons.changed = ( command.buttons.changed & ~( jump | duck ) ) |
								  ( ( previous_buttons ^ command.buttons.value ) & ( jump | duck ) );
		command.buttons.scroll &= ~( jump | duck );
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		return true;
	}

	bool jumpbug::on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, float jump_impulse, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, bool native_duck_held )
	{
		using namespace velocity::game;
		if ( !command.message.m_base || !query || !( physical_buttons & 2 ) || ( physical_buttons & 4 ) ||
			 !fast_fall( path, jump_impulse ) )
		{
			return false;
		}
		auto end = path.origin + path.velocity * ( 1.f / 64.f );
		end.z -= .5f * path.gravity / ( 64.f * 64.f ) + 2.f;
		const auto result = query( path.origin, end, path.mins, path.maxs, context );
		if ( !flat_contact( result, path.standable_normal ) )
		{
			return false;
		}
		constexpr float tick = 1.f / 64.f;
		auto fraction = result->fraction;
		if ( native_duck_held )
		{
			const auto fall_distance = -path.velocity.z * tick + .5f * path.gravity * tick * tick;
			fraction = ( path.origin.z - result->end.z - 1.f ) / fall_distance;
		}
		const auto release_at = std::clamp( std::ceil( fraction * 64.f ) * tick, tick, native_duck_held ? 62.f * tick : 63.f * tick );
		const auto jump_at = native_duck_held ? release_at + tick : release_at;
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}
		std::array<proto::subtick_move_step, 4> steps{ };
		const auto set = [ & ]( int index, std::uint64_t button, bool pressed, float at ) {
			auto& step = steps[ index ];
			step.set_button( button );
			step.set_pressed( pressed );
			step.set_when( at );
		};
		set( 0, 4, true, 0 );
		set( 1, 4, false, release_at );
		set( 2, 2, false, 0 );
		set( 3, 2, true, jump_at );
		if ( !replace_command_steps( base, layout, functions, 6, 0,
									 std::span( steps ).subspan( native_duck_held ? 1 : 0 ) ) )
		{
			return false;
		}

		command.buttons.value = ( command.buttons.value & ~std::uint64_t{ 4 } ) | 2;
		command.buttons.changed |= 6;
		command.buttons.scroll &= ~std::uint64_t{ 6 };
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		return true;
	}
} // namespace features::movement
