#include <core/features/movement/movement.hpp>
#include <core/features/movement/contact_timing.hpp>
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
				   jump_impulse >= 0.f && path.velocity.z < -20.f;
		}

		bool flat_contact( const std::optional<velocity::game::trace_result>& contact, float standable_normal )
		{
			return contact && !contact->all_solid && std::isfinite( contact->fraction ) && contact->fraction > 0.f &&
				   contact->fraction < 1.f && finite( contact->normal ) && finite( contact->end ) &&
				   contact->normal.length_sqr( ) <= 1.01f && contact->normal.z >= standable_normal;
		}
	}

	bool jumpbug::prepare_crouch( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, float jump_impulse, std::uint64_t physical_buttons, std::uint64_t previous_buttons, contact_trace query, std::uintptr_t context )
	{
		using namespace velocity::game;
		constexpr std::uint64_t jump = 2, duck = 4;
		constexpr float tick = 1.f / 64.f;
		if ( !command.message.m_base || !query || ( physical_buttons & duck ) ||
			 ( !( physical_buttons & jump ) && path.velocity.z >= -540.f ) ||
			 !fast_fall( path, jump_impulse ) )
		{
			return false;
		}

		bool found_contact=false;
		auto start=path.origin;
		for (int i=1;i<=2;++i) {
			const float time=i*tick;
			auto end=path.origin+path.velocity*time;
			end.z-=.5f*path.gravity*time*time;
			const auto contact=query(start,end,path.mins,path.maxs,context);
			if (!contact || contact->all_solid || !std::isfinite(contact->fraction)) return false;
			if (contact->hit || contact->fraction<1.f) {
				// Never steal a current-tick landing from bhop if on_create_move declined it.
				if (i==1) return false;
				found_contact=flat_contact(contact,path.standable_normal);
				break;
			}
			start=end;
		}
		if (!found_contact) return false;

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

	bool jumpbug::on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout, const velocity::game::command_functions& functions, const contact_path& path, float jump_impulse, std::uint64_t physical_buttons, contact_trace query, std::uintptr_t context, bool native_crouched )
	{
		using namespace velocity::game;
		if ( !command.message.m_base || !query ||
			 ( !( physical_buttons & 2 ) && path.velocity.z >= -540.f ) ||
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
		const float drop=path.origin.z-result->end.z;
		const auto impact=falling_time(drop,path.velocity.z,path.gravity);
		const auto earliest=falling_time(std::max(0.f,drop-2.f),path.velocity.z,path.gravity);
		// Allow triggering on the tick where we enter the 2-unit ground snap band
		// (*earliest < tick) even if exact impact is slightly past tick end; this
		// eliminates the < 1/64 tick dead zone on the following tick.
		if (!impact || !earliest || *earliest >= tick) return false;
		const auto release=jumpbug_release_fraction(*earliest/tick,*impact/tick);
		if (!release) return false;
		const float release_at=*release;
		// Cannot crouch and uncrouch at the exact same timestamp 0.f; let bhop handle it.
		if (!native_crouched && release_at <= 0.f) return false;
		const bool restore_duck = (physical_buttons & 4) != 0 && release_at + tick < 1.f;

		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons )
		{
			return false;
		}
		std::array<proto::subtick_move_step,6> steps{};
		std::size_t count=0;
		const auto add=[&](std::uint64_t button,bool pressed,float when) {
			auto& step=steps[count++]; step.set_button(button); step.set_pressed(pressed); step.set_when(when);
		};
		if (release_at > 0.f) {
			add(2,false,0.f);
			if (!native_crouched) add(4,true,0.f);
		}
		add(2,true,release_at);
		add(4,false,release_at);
		// Plaguecheat 0x53c219: never leave IN_JUMP held in base buttons after the
		// subtick jump pulse, otherwise the next tick hits jump spam_penalty.
		if (release_at + tick <= 1.f) add(2,false,release_at+tick);
		if (restore_duck) add(4,true,release_at+tick);
		if (!replace_command_steps(base,layout,functions,6,0,std::span(steps).first(count))) return false;

		command.buttons.value = (command.buttons.value & ~std::uint64_t{6}) | (restore_duck ? 4 : 0);
		command.buttons.changed |= 6;
		command.buttons.scroll &= ~std::uint64_t{ 6 };
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;

		return true;
	}
} // namespace features::movement
