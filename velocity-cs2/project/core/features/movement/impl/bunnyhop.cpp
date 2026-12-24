
// ================================================================================
// [TG] @imguisource_bot -> @ImGui_Source_FIXNEY (ImGui Source) -> @il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/movement/movement.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace features::movement {
	std::optional<movement_contact> predict_contact( const contact_path& path, contact_trace query,
													 std::uintptr_t context )
	{
		const auto finite = []( const math::vector3& value ) {
			return std::isfinite( value.x ) && std::isfinite( value.y ) && std::isfinite( value.z );
		};
		if ( !query || !finite( path.origin ) || !finite( path.velocity ) || !finite( path.mins ) ||
			 !finite( path.maxs ) || path.mins.x > path.maxs.x || path.mins.y > path.maxs.y ||
			 path.mins.z > path.maxs.z || !std::isfinite( path.gravity ) || path.gravity < 0 ||
			 !std::isfinite( path.standable_normal ) || path.standable_normal < 0 || path.standable_normal > 1 )
		{
			return { };
		}
		constexpr auto probes = 4;
		constexpr auto interval = 1.f / 64.f;
		const auto position_at = [ & ]( float time ) {
			auto position = path.origin + path.velocity * time;
			position.z -= .5f * path.gravity * time * time;
			return position;
		};
		std::optional<movement_contact> ground_candidate;
		for ( int i = 0; i < probes; ++i )
		{
			const auto start_time = interval * float( i ) / probes;
			const auto end_time = interval * float( i + 1 ) / probes;
			const auto start = position_at( start_time ), end = position_at( end_time );
			auto result = query( start, end, path.mins, path.maxs, context );
			if ( !result )
			{
				return { };
			}
			if ( result->all_solid || result->fraction < 0 )
			{
				continue;
			}
			bool ground_probe = false;
			if ( result->fraction >= 1 )
			{
				result = query( end, end - math::vector3{ 0, 0, 2 }, path.mins, path.maxs, context );
				if ( !result )
				{
					return { };
				}
				if ( result->all_solid || result->fraction < 0 || result->fraction >= 1 )
				{
					continue;
				}
				ground_probe = true;
			}
			if ( !std::isfinite( result->fraction ) || !finite( result->normal ) ||
				 result->normal.length_sqr( ) > 1.01f )
			{
				return { };
			}
			const auto fraction = ( float( i ) + ( ground_probe ? 1.f : result->fraction ) ) / probes;
			auto velocity = path.velocity;
			velocity.z -= path.gravity * interval * fraction;
			if ( result->normal.z < path.standable_normal || velocity.dot( result->normal ) >= 0 )
			{
				return { };
			}
			constexpr auto upward_ground_limit = 140.f;
			if ( ground_probe && velocity.z > upward_ground_limit )
			{
				continue;
			}
			const auto clipped = velocity - result->normal * velocity.dot( result->normal );
			const movement_contact contact{ std::clamp( std::ceil( fraction * 64.f ) / 64.f, 1.f / 64.f, 1.f ),
											result->normal, clipped,
											result->normal.z < .999f && clipped.z > upward_ground_limit, ground_probe };
			if ( !ground_probe || result->normal.z >= .999f )
			{
				return contact;
			}
			if ( !ground_candidate )
			{
				ground_candidate = contact;
			}
		}
		return ground_candidate;
	}
	std::optional<movement_contact> bhop::contact( std::uintptr_t pawn, std::uintptr_t movement_services,
												   const systems::prediction::state& prestate, bool holding_duck,
												   float gravity, float standable_normal, const bhop_schema* schema )
	{
		const bhop_schema legacy{systems::schemas::lookup("C_BasePlayerPawn", "m_pMovementServices"), systems::schemas::lookup("C_BaseModelEntity", "m_Collision"), systems::schemas::lookup("CCollisionProperty", "m_vecMins"), systems::schemas::lookup("CCollisionProperty", "m_vecMaxs"), systems::schemas::lookup("CCSPlayer_MovementServices", "m_flDuckAmount"), systems::schemas::lookup("C_BaseEntity", "m_flGravityScale")};
		const auto& fields=schema ? *schema : legacy;
		if ( !pawn || !movement_services || ( prestate.flags & 1 ) ||
			 memory::safe_read<std::uintptr_t>(
				 pawn + fields.movement_services ) != movement_services )
		{
			return { };
		}
		const auto hulls = systems::prediction::movement_hulls( );
		static thread_local std::optional<std::uint32_t> ducked_offset;
		if ( !ducked_offset ) ducked_offset = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_bDucked" ) );
		const auto crouched = ducked_offset ? memory::safe_read<std::uint8_t>( movement_services + *ducked_offset ) : std::nullopt;
		if ( !hulls || !crouched || *crouched > 1 ) return { };
		const auto& hull = *crouched ? hulls->ducked : hulls->standing;
		const auto duck = memory::safe_read<float>(
			movement_services + fields.duck );
		const auto gravity_scale =
			memory::safe_read<float>( pawn + fields.gravity );
		if ( !duck || !gravity_scale || !std::isfinite( *duck ) || *duck < 0 || *duck > 1 ||
			 !std::isfinite( *gravity_scale ) || *gravity_scale < 0 )
		{
			return { };
		}
		contact_path path{
			prestate.networked_origin, prestate.networked_velocity, hull.mins, hull.maxs, gravity * *gravity_scale,
			standable_normal
		};
		if ( holding_duck && *duck > 0 )
		{
			path.origin.z -= ( hulls->standing.maxs.z - path.maxs.z ) * .5f;
			path.maxs = hulls->standing.maxs;
		}
		return predict_contact( path, &velocity::game::trace_player_bbox, pawn );
	}
	bool bhop::on_create_move( velocity::game::native_command& command, const velocity::game::command_layout& layout,
							   const velocity::game::command_functions& functions,
							   const systems::prediction::state& prestate, std::uintptr_t pawn,
							   std::uintptr_t movement_services, std::uint64_t physical_buttons,
							   const bhop_physics& physics, std::optional<bool> held_override, const bhop_schema* schema )
	{
		using namespace velocity::game;
		constexpr std::uint64_t jump = 2;
		if ( !( physical_buttons & jump ) || !command.message.m_base )
		{
			return false;
		}
		auto& base = *proto::impl_ptr<proto::base_usercmd_pb>( command.message.m_base );
		auto* buttons = command_button_message( base, layout, functions );
		if ( !buttons || !repeated_valid( base.m_subtick_moves ) )
		{
			return false;
		}
		if ( physics.auto_bunnyhopping )
		{
			const auto before = command.buttons.value;
			command.buttons.value = ( before & ~jump ) | ( physical_buttons & jump );
			command.buttons.changed |= ( before ^ command.buttons.value ) & jump;
		}
		else
		{
			bool held{};
			if (held_override) held=*held_override;
			else {
				const auto native_buttons = memory::safe_read<command_buttons>(movement_services + systems::schemas::lookup( "CPlayer_MovementServices", "m_nButtons" ));
				const auto old_jump = memory::safe_read<std::uint8_t>(movement_services + systems::schemas::lookup( "CCSPlayer_MovementServices", "m_LegacyJump" ) + systems::schemas::lookup( "CCSPlayerLegacyJump", "m_bOldJumpPressed" ));
				if (!native_buttons || !old_jump || *old_jump>1) {
					return false;
				}
				held = ( native_buttons->value & jump ) != 0 || *old_jump != 0;
			}
			auto& moves = base.m_subtick_moves;
			const auto previous_size = moves.m_current_size;
			const bool reserved_first = acquire_command_step( moves, layout, functions ) != nullptr;
			const bool reserved_second = reserved_first && acquire_command_step( moves, layout, functions ) != nullptr;
			moves.m_current_size = previous_size;
			if ( !reserved_second )
			{
				return false;
			}
			int retained = 0;
			for ( int i = 0; i < previous_size; ++i )
			{
				const auto* source = proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ i ] );
				if ( !( source->m_has_bits.bits[ 0 ] & 1 ) || !( source->m_button & jump ) )
				{
					*proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ retained++ ] ) = *source;
				}
			}
			moves.m_current_size = retained;
			command.buttons.value &= ~jump;
			command.buttons.changed &= ~jump;
			command.buttons.scroll &= ~jump;
			const auto add = [ & ]( bool pressed, float when ) {
				if ( auto* step = acquire_command_step( moves, layout, functions ) )
				{
					step->set_button( jump );
					step->set_pressed( pressed );
					step->set_when( when );
				}
			};
			std::optional<float> when;
			if ( prestate.flags & 1 )
			{
				if ( !held )
				{
					when = 0.f;
				}
				else
				{
					const auto penalty = std::clamp( std::ceil( physics.spam_penalty * 64.f * 64.f ) / 64.f,
													 1.f / 64.f, 1.f );
					if ( penalty / 64.f >= physics.spam_penalty )
					{
						when = penalty;
					}
				}
			}
			else
			{
				const auto landing = contact( pawn, movement_services, prestate, ( physical_buttons & 4 ) != 0,
											  physics.gravity, physics.standable_normal, schema );
				if ( landing && !landing->sliding_uphill &&
					 ( landing->fraction < 1.f || !landing->ground_probe ) )
				{
					when = std::fmin( landing->fraction + 1.f / 64.f, 1.f );
				}
			}
			if ( held || !when )
			{
				add( false, 0.f );
			}
			if ( when && ( !held || *when / 64.f >= physics.spam_penalty ) )
			{
				add( true, *when );
			}
			sort_command_steps( moves );
		}
		buttons->set_buttonstate1( command.buttons.value );
		buttons->set_buttonstate2( command.buttons.changed );
		buttons->set_buttonstate3( command.buttons.scroll );
		base.m_has_bits.bits[ 0 ] |= 2;
		return true;
	}
} // namespace features::movement
