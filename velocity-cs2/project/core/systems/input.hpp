
// ================================================================================
// Телеграм экосистема:
// - Бот: t.me/imguisource_bot
// - Канал 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// - Канал 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <core/systems/commands.hpp>
#include <core/systems/input_angles.hpp>

namespace systems {
	class movement_mode_tracker {
	public:
		[[nodiscard]] bool update( std::uintptr_t pawn, std::uint32_t handle, int sequence, std::uint8_t type )
		{
			if ( !pawn || sequence < 0 )
			{
				*this = { };
				return false;
			}
			auto& command = commands_[ std::size_t( sequence ) % commands_.size( ) ];
			if ( command.pawn == pawn && command.handle == handle && command.sequence == sequence )
			{
				return command.changed;
			}
			const bool changed = pawn_ == pawn && handle_ == handle && type_ != type;
			command = { pawn, handle, sequence, changed };
			pawn_ = pawn;
			handle_ = handle;
			type_ = type;
			return changed;
		}

	private:
		struct command_state {
			std::uintptr_t pawn{ };
			std::uint32_t handle{ };
			int sequence{ -1 };
			bool changed{ };
		};
		std::array<command_state, velocity::game::max_command_ring_size> commands_{ };
		std::uintptr_t pawn_{ };
		std::uint32_t handle_{ };
		std::uint8_t type_{ };
	};

	class input {
	public:
		[[nodiscard]] static std::optional<velocity::game::command_frame> capture_movement_frame(
			std::uintptr_t native_input, const velocity::game::command_frame& command,
			const velocity::game::input_angle_layout& layout )
		{
			const auto angles = velocity::game::read_input_angles_object( native_input, layout );
			if ( !angles )
			{
				return { };
			}
			for ( const auto value : { angles->x, angles->y, angles->z } )
			{
				if ( !std::isfinite( value ) || std::abs( value ) > 3600 )
				{
					return { };
				}
			}
			auto frame = command;
			frame.angles = *angles;
			return frame;
		}
		[[nodiscard]] static std::uint64_t capture_movement_buttons( const velocity::game::command_frame& frame,
																	 std::uint64_t native_buttons, bool bunnyhop,
																	 bool steering )
		{
			if ( steering )
			{
				constexpr std::uint64_t movement_keys = 0x1061e;
				return ( frame.movement_buttons & ~movement_keys ) | ( native_buttons & movement_keys );
			}
			return bunnyhop ? ( frame.movement_buttons & ~std::uint64_t( 2 ) ) | ( native_buttons & 2 )
							: frame.movement_buttons;
		}
	};
} // namespace systems
