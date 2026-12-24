
// ================================================================================
// Community links:
// - @imguisource_bot
// - @ImGui_Source_FIXNEY (ImGui Source)
// - @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/proto/proto.hpp>
#include <utilities/math/math.hpp>
#include <utilities/memory/memory.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
namespace velocity::game {
	struct command_buttons {
		std::uintptr_t vtable{ };
		std::uint64_t value{ }, changed{ }, scroll{ };
	};
	struct native_command {
		std::uintptr_t vtable{ };
		std::int32_t number{ }, number_padding{ };
		std::uintptr_t proto_vtable{ }, arena{ };
		proto::csgo_usercmd_pb message{ };
		command_buttons buttons{ };
		std::array<std::byte, 0x20> tail{ };
	};

	[[nodiscard]] bool prepare_command_history( native_command& command );
	inline constexpr unsigned max_command_ring_size = 1024;
	struct command_ring_layout {
		std::uint32_t count{}, stride{}, sequence{}, number{}, kind{};
	};
	inline bool valid_command_ring_layout( const command_ring_layout& ring )
	{
		return ring.count >= 2 && ring.count <= max_command_ring_size && ring.stride >= sizeof( native_command ) && ring.stride <= 4096 && ring.stride % alignof( native_command ) == 0 && ring.sequence >= ring.count * ring.stride && ring.sequence < 0x1000000 && ring.sequence % alignof( int ) == 0 && ring.number == offsetof( native_command, number ) && ring.kind >= offsetof( native_command, tail ) && ring.kind <= ring.stride - sizeof( int ) && ring.kind % alignof( int ) == 0;
	}
	struct command_layout {
		std::uintptr_t command_vtable{ }, command_proto_vtable{ }, buttons_vtable{ }, base_vtable{ }, angles_vtable{ },
			buttons_proto_vtable{ }, subtick_vtable{ }, history_vtable{ };
		command_ring_layout ring;
	};
	struct command_frame {
		int sequence{ }, legacy_number{ }, client_tick{ }, kind{ }, history{ }, subticks{ };
		std::uint64_t buttons{ }, changed{ }, scroll{ }, protobuf_buttons{ }, protobuf_changed{ }, protobuf_scroll{ },
			movement_buttons{ };
		std::uint32_t pawn_handle{ };
		bool has_pawn_handle{ }, jump_edge{ }, jump_pressed{ };
		math::vector3 angles{ };
		float forward{ }, left{ }, up{ }, desired_forward{ }, desired_left{ }, first_subtick_when{ };
	};

	struct command_crc {
		std::array<std::uint8_t, 64> bytes{ };
		std::size_t size{ };
	};
	inline command_crc serialize_command_crc( const command_frame& frame )
	{
		command_crc result{ };
		auto* out = result.bytes.data( );
		const std::array<std::uint64_t, 3> buttons{ frame.protobuf_buttons, frame.protobuf_changed,
													frame.protobuf_scroll };
		*out++ = 0x1a;
		auto* button_size = out++;
		for ( unsigned i = 0; i < 3; ++i )
		{
			*out++ = 0x08 + 8 * i;
			auto value = buttons[ i ];
			while ( value >= 0x80 )
			{
				*out++ = static_cast<std::uint8_t>( ( value & 0x7f ) | 0x80 );
				value >>= 7;
			}
			*out++ = static_cast<std::uint8_t>( value );
		}
		*button_size = static_cast<std::uint8_t>( out - button_size - 1 );
		const std::array<float, 3> angles{ frame.angles.x, frame.angles.y, frame.angles.z };
		*out++ = 0x22;
		*out++ = 15;
		for ( unsigned i = 0; i < 3; ++i )
		{
			*out++ = 0x0d + 8 * i;
			std::memcpy( out, &angles[ i ], 4 );
			out += 4;
		}
		result.size = out - result.bytes.data( );
		return result;
	}
	inline std::optional<command_crc> read_command_crc( std::uintptr_t base )
	{
		const auto tagged = memory::safe_read<std::uintptr_t>( base + 0x30 );
		if ( !tagged || !*tagged )
		{
			return { };
		}

		const auto data = memory::safe_read<std::uintptr_t>( *tagged & ~std::uintptr_t( 3 ) );
		if ( !data || *data < 24 )
		{
			return { };
		}
		const auto length = memory::safe_read<std::size_t>( *data - 24 );
		if ( !length || *length > 64 )
		{
			return { };
		}
		command_crc result{ };
		result.size = *length;
		if ( *length && !memory::copy_read( *data, result.bytes.data( ), *length ) )
		{
			return { };
		}
		return result;
	}
	inline bool repeated_valid( const auto& field )
	{
		if ( field.m_current_size < 0 || field.m_total_size < field.m_current_size || field.m_total_size > 4096 )
		{
			return false;
		}
		if ( !field.m_current_size )
		{
			return true;
		}
		const auto rep = reinterpret_cast<std::uintptr_t>( field.m_rep );
		if ( !rep || rep > std::numeric_limits<std::uintptr_t>::max( ) - 8 - std::size_t( field.m_total_size ) * 8 )
		{
			return false;
		}
		const auto allocated = memory::safe_read<int>( rep );
		return allocated && *allocated >= field.m_current_size && *allocated <= field.m_total_size;
	}

	inline std::optional<command_frame> read_current_command( std::uintptr_t storage, unsigned controller_index,
															  const command_layout& layout, int* stage = nullptr,
															  std::uintptr_t selected = 0 )
	{
		auto progress = [ & ]( int n ) {
			if ( stage )
			{
				*stage = n;
			}
		};
		progress( 1 );
		if ( !storage || !controller_index || controller_index > 64 || !valid_command_ring_layout( layout.ring ) )
		{
			return { };
		}
		if ( selected && selected > std::numeric_limits<std::uintptr_t>::max( ) - layout.ring.number - sizeof( int ) ) return {};
		const auto manager = memory::safe_read<std::uintptr_t>( storage );
		if ( !manager || !*manager || *manager > std::numeric_limits<std::uintptr_t>::max( ) - 64 * 8 )
		{
			return { };
		}
		const auto slot = *manager + ( controller_index - 1 ) * 8;
		const auto ring = memory::safe_read<std::uintptr_t>( slot );
		if ( !ring || !*ring || *ring > std::numeric_limits<std::uintptr_t>::max( ) - layout.ring.sequence - sizeof( int ) )
		{
			return { };
		}
		progress( 2 );
		const auto head = memory::safe_read<int>( *ring + layout.ring.sequence );
		const auto sequence = selected ? memory::safe_read<int>( selected + layout.ring.number ) : head;
		if ( !head || *head <= 0 || !sequence || *sequence <= 0 ||
			 ( selected &&
			   std::abs( std::int64_t( *head ) - *sequence ) >= std::int64_t( layout.ring.count ) ) )
		{
			return { };
		}
		const auto address = *ring + std::size_t( *sequence % layout.ring.count ) * layout.ring.stride;
		if ( selected && selected != address )
		{
			return { };
		}
		const auto cmd = memory::safe_read<native_command>( address );
		if ( !cmd || cmd->number != *sequence || cmd->vtable != layout.command_vtable ||
			 cmd->proto_vtable != layout.command_proto_vtable || cmd->buttons.vtable != layout.buttons_vtable )
		{
			return { };
		}
		progress( 3 );
		if ( !( cmd->message.m_has_bits.bits[ 0 ] & 1 ) )
		{
			return { };
		}
		const auto base_address = reinterpret_cast<std::uintptr_t>( cmd->message.m_base );
		if ( !base_address || base_address > std::numeric_limits<std::uintptr_t>::max( ) - 0x88 ||
			 memory::safe_read<std::uintptr_t>( base_address ) != layout.base_vtable )
		{
			return { };
		}
		const auto base = memory::safe_read<proto::base_usercmd_pb>( base_address + proto::message_impl_offset );
		if ( !base || !repeated_valid( base->m_subtick_moves ) || !repeated_valid( cmd->message.m_input_history ) )
		{
			return { };
		}
		progress( 4 );
		const auto angle_address = reinterpret_cast<std::uintptr_t>( base->m_viewangles );
		if ( !angle_address || angle_address > std::numeric_limits<std::uintptr_t>::max( ) - 0x28 ||
			 memory::safe_read<std::uintptr_t>( angle_address ) != layout.angles_vtable )
		{
			return { };
		}
		const auto angles = memory::safe_read<proto::msg_qangle>( angle_address + proto::message_impl_offset );
		if ( !angles || !std::isfinite( angles->m_x ) || !std::isfinite( angles->m_y ) ||
			 !std::isfinite( angles->m_z ) || !std::isfinite( base->m_forwardmove ) ||
			 !std::isfinite( base->m_leftmove ) || !std::isfinite( base->m_upmove ) )
		{
			return { };
		}
		progress( 5 );
		command_frame result{ };
		result.sequence = *sequence;
		result.legacy_number = base->m_legacy_command_number;
		result.client_tick = base->m_client_tick;
		const auto kind = memory::safe_read<int>( address + layout.ring.kind );
		if ( !kind ) return {};
		result.kind = *kind;
		result.buttons = cmd->buttons.value;
		result.changed = cmd->buttons.changed;
		result.scroll = cmd->buttons.scroll;
		result.angles = { angles->m_x, angles->m_y, angles->m_z };
		result.forward = base->m_forwardmove;
		result.left = base->m_leftmove;
		result.up = base->m_upmove;
		result.desired_forward = result.forward;
		result.desired_left = result.left;
		result.movement_buttons = result.buttons;
		result.history = cmd->message.m_input_history.m_current_size;
		result.subticks = base->m_subtick_moves.m_current_size;
		result.has_pawn_handle = base->m_has_bits.bits[ 0 ] & 0x20000;
		result.pawn_handle = base->m_pawn_entity_handle;
		if ( base->m_has_bits.bits[ 0 ] & 2 )
		{
			const auto pointer = reinterpret_cast<std::uintptr_t>( base->m_buttons_pb );
			if ( !pointer || pointer > std::numeric_limits<std::uintptr_t>::max( ) - 0x30 ||
				 memory::safe_read<std::uintptr_t>( pointer ) != layout.buttons_proto_vtable )
			{
				return { };
			}
			const auto buttons = memory::safe_read<proto::in_button_state_pb>( pointer + proto::message_impl_offset );
			if ( !buttons )
			{
				return { };
			}
			result.protobuf_buttons = buttons->m_buttonstate1;
			result.protobuf_changed = buttons->m_buttonstate2;
			result.protobuf_scroll = buttons->m_buttonstate3;
		}
		progress( 6 );
		if ( result.subticks )
		{
			constexpr std::uint64_t movement_keys = 0x1061e;
			const auto rep = reinterpret_cast<std::uintptr_t>( base->m_subtick_moves.m_rep );
			for ( int i = 0; i < result.subticks; ++i )
			{
				const auto element = memory::safe_read<std::uintptr_t>( rep + 8 + std::size_t( i ) * 8 );
				if ( !element || !*element || *element > std::numeric_limits<std::uintptr_t>::max( ) - 0x38 ||
					 memory::safe_read<std::uintptr_t>( *element ) != layout.subtick_vtable )
				{
					return { };
				}
				const auto pressed = memory::safe_read<std::uint8_t>( *element + 0x20 );
				if ( !pressed || *pressed > 1 )
				{
					return { };
				}
				const auto step = memory::safe_read<proto::subtick_move_step>( *element + proto::message_impl_offset );
				if ( !step || !std::isfinite( step->m_when ) || step->m_when < 0 || step->m_when > 1.001f )
				{
					return { };
				}
				if ( !i )
				{
					result.first_subtick_when = step->m_when;
				}
				const auto bits = step->m_has_bits.bits[ 0 ];
				const auto button = bits & 1 ? step->m_button & movement_keys : 0;
				if ( button & 2 )
				{
					result.jump_edge = true;
					result.jump_pressed = *pressed;
				}
				if ( button )
				{
					if ( *pressed )
					{
						result.movement_buttons |= button;
					}
					else
					{
						result.movement_buttons &= ~button;
					}
				}
				if ( bits & 8 )
				{
					if ( !std::isfinite( step->m_analog_forward_delta ) )
					{
						return { };
					}
					result.desired_forward =
						std::clamp( result.desired_forward + step->m_analog_forward_delta, -1.f, 1.f );
				}
				if ( bits & 0x10 )
				{
					if ( !std::isfinite( step->m_analog_left_delta ) )
					{
						return { };
					}
					result.desired_left = std::clamp( result.desired_left + step->m_analog_left_delta, -1.f, 1.f );
				}
			}
		}
		if ( result.history )
		{
			const auto element = memory::safe_read<std::uintptr_t>(
				reinterpret_cast<std::uintptr_t>( cmd->message.m_input_history.m_rep ) + 8 );
			if ( !element || !*element || memory::safe_read<std::uintptr_t>( *element ) != layout.history_vtable )
			{
				return { };
			}
		}
		progress( 7 );
		if ( memory::safe_read<std::uintptr_t>( storage ) != manager ||
			 memory::safe_read<std::uintptr_t>( slot ) != ring ||
			 memory::safe_read<int>( *ring + layout.ring.sequence ) != head ||
			 memory::safe_read<int>( address + layout.ring.number ) != sequence ||
			 memory::safe_read<std::uintptr_t>( address + 0x40 ) != base_address ||
			 memory::safe_read<int>( base_address + 0x20 ) != result.subticks ||
			 memory::safe_read<std::uintptr_t>( base_address + 0x28 ) !=
				 reinterpret_cast<std::uintptr_t>( base->m_subtick_moves.m_rep ) )
		{
			return { };
		}
		progress( 0 );
		return result;
	}
	struct movement_input {
		float slowwalk_speed{ };
		bool bunnyhop{ }, fastladder{ }, edgejump{ }, edgestop{ }, jumpbug{ }, edgebug{ };
		int edgebug_mode{ 1 }, edgebug_passes{ 1 };
		bool edgebug_jump_steps{ };
		bool airstrafe{ }, fully_directional{ };
	};
	void poll_command_bindings( );
	void update_command_input( const movement_input& requested );
	[[nodiscard]] bool scoreboard_input_held( );
} // namespace velocity::game
