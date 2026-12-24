
// ================================================================================
// TG Project: @imguisource_bot
// Main: @ImGui_Source_FIXNEY - ImGui Source
// Additional: @il2cpp_src - shit src 🧨
// ================================================================================

#pragma once
#include <core/systems/commands.hpp>
#include <span>
#include <utility>
namespace velocity::game {
	struct replay_player_clock {
		int tick{};
		float fraction{};
		bool has_tick{}, has_fraction{};
	};
	inline replay_player_clock capture_replay_player_clock( const proto::input_history_entry& entry )
	{
		return { entry.m_player_tick_count, entry.m_player_tick_fraction,
			entry.has_player_tick_count( ), entry.has_player_tick_fraction( ) };
	}
	inline void restore_replay_player_clock( proto::input_history_entry& entry, const replay_player_clock& clock )
	{
		if ( clock.has_tick ) entry.set_player_tick_count( clock.tick );
		if ( clock.has_fraction ) entry.set_player_tick_fraction( clock.fraction );
	}

	struct command_functions {
		using allocate_fn = std::uintptr_t ( * )( std::uintptr_t );
		using append_fn = std::uintptr_t ( * )( void*, std::uintptr_t );
		using mutable_string_fn = std::uintptr_t ( * )( void*, std::uintptr_t );
		using assign_string_fn = std::uintptr_t ( * )( std::uintptr_t, const char*, std::size_t );
		allocate_fn allocate_subtick{ }, allocate_buttons{ };
		append_fn append{ };
		mutable_string_fn mutable_string{ };
		assign_string_fn assign_string{ };
		[[nodiscard]] bool ready( ) const
		{
			return allocate_subtick && allocate_buttons && append && mutable_string && assign_string;
		}
	};
	inline std::optional<std::uintptr_t> command_arena( std::uintptr_t raw )
	{
		const auto bits = memory::safe_read<std::uintptr_t>( raw + 8 );
		if ( !bits )
		{
			return { };
		}
		const auto arena = *bits & ~std::uintptr_t( 3 );
		return *bits & 1 ? memory::safe_read<std::uintptr_t>( arena ) : std::optional{ arena };
	}
	inline proto::subtick_move_step* acquire_command_step( proto::repeated_ptr_field<proto::subtick_move_step>& moves,
														   const command_layout& layout,
														   const command_functions& functions )
	{
		if ( !functions.ready( ) || !repeated_valid( moves ) || moves.m_current_size >= 4096 )
		{
			return nullptr;
		}
		auto allocated = 0;
		if ( moves.m_rep )
		{
			const auto n = memory::safe_read<int>( reinterpret_cast<std::uintptr_t>( moves.m_rep ) );
			if ( !n || *n < 0 || *n > moves.m_total_size )
			{
				return nullptr;
			}
			allocated = *n;
		}
		if ( moves.m_current_size < allocated )
		{
			const auto raw = memory::safe_read<std::uintptr_t>( reinterpret_cast<std::uintptr_t>( moves.m_rep ) + 8 +
																std::size_t( moves.m_current_size ) * 8 );
			if ( !raw || !*raw || memory::safe_read<std::uintptr_t>( *raw ) != layout.subtick_vtable )
			{
				return nullptr;
			}
			auto* step = reinterpret_cast<proto::subtick_move_step*>( *raw + proto::message_impl_offset );
			*step = { };
			++moves.m_current_size;
			return step;
		}
		const auto raw = functions.allocate_subtick( reinterpret_cast<std::uintptr_t>( moves.m_arena ) );
		if ( !raw || memory::safe_read<std::uintptr_t>( raw ) != layout.subtick_vtable )
		{
			return nullptr;
		}
		if ( functions.append( &moves, raw ) != raw )
		{
			return nullptr;
		}
		return reinterpret_cast<proto::subtick_move_step*>( raw + proto::message_impl_offset );
	}
	inline proto::in_button_state_pb* command_button_message( proto::base_usercmd_pb& base,
															  const command_layout& layout,
															  const command_functions& functions )
	{
		auto raw = reinterpret_cast<std::uintptr_t>( base.m_buttons_pb );
		if ( !raw )
		{
			const auto arena = command_arena( reinterpret_cast<std::uintptr_t>( &base ) - proto::message_impl_offset );
			if ( !arena || !functions.allocate_buttons )
			{
				return nullptr;
			}
			raw = functions.allocate_buttons( *arena );
			if ( !raw || memory::safe_read<std::uintptr_t>( raw ) != layout.buttons_proto_vtable )
			{
				return nullptr;
			}
			base.m_buttons_pb = reinterpret_cast<proto::in_button_state_pb*>( raw );
		}
		if ( memory::safe_read<std::uintptr_t>( raw ) != layout.buttons_proto_vtable )
		{
			return nullptr;
		}
		return reinterpret_cast<proto::in_button_state_pb*>( raw + proto::message_impl_offset );
	}
	inline bool assign_command_crc( proto::base_usercmd_pb& base, const command_frame& frame,
									const command_functions& functions )
	{
		if ( !functions.mutable_string || !functions.assign_string )
		{
			return false;
		}
		const auto arena = command_arena( reinterpret_cast<std::uintptr_t>( &base ) - proto::message_impl_offset );
		if ( !arena )
		{
			return false;
		}
		const auto bytes = serialize_command_crc( frame );
		const auto string = functions.mutable_string( &base.m_move_crc, *arena );
		if ( !string )
		{
			return false;
		}
		functions.assign_string( string, reinterpret_cast<const char*>( bytes.bytes.data( ) ), bytes.size );
		base.m_has_bits.bits[ 0 ] |= 1;
		return true;
	}

	class movement_speed_controller {
	public:
		float update( std::uint64_t owner, int sequence, double now, float target, float measured, float resistance,
					  float maximum_acceleration )
		{
			if ( !owner || sequence < 0 || !std::isfinite( now ) || !std::isfinite( target ) ||
				 !std::isfinite( measured ) || !std::isfinite( resistance ) || !std::isfinite( maximum_acceleration ) ||
				 target < 0 || resistance < 0 || maximum_acceleration <= 0 )
			{
				*this = { };
				return 0.f;
			}
			if ( owner_ != owner || sequence < sequence_ || now < time_ || now - time_ > .25 ||
				 std::abs( target - target_ ) > .5f )
			{
				*this = { };
				owner_ = owner;
				sequence_ = -1;
				time_ = now;
				target_ = target;
			}
			const auto error = target - measured;
			const auto drive = resistance + 16.f * error + correction_;
			if ( sequence != sequence_ )
			{
				const auto dt = float( std::clamp( now - time_, 0., .05 ) );

				if ( ( drive > 0 && drive < maximum_acceleration ) || ( drive >= maximum_acceleration && error < 0 ) ||
					 ( drive <= 0 && error > 0 ) )
				{
					correction_ =
						std::clamp( correction_ + 64.f * error * dt, -maximum_acceleration, maximum_acceleration );
				}
				sequence_ = sequence;
				time_ = now;
			}
			return std::clamp( ( resistance + 16.f * error + correction_ ) / maximum_acceleration, 0.f, 1.f );
		}

	private:
		std::uint64_t owner_{ };
		int sequence_{ -1 };
		double time_{ };
		float target_{ }, correction_{ };
	};
	inline math::vector2 slowwalk_axes( float forward, float left, float speed )
	{
		if ( !std::isfinite( forward ) || !std::isfinite( left ) || !std::isfinite( speed ) )
		{
			return { };
		}
		const auto length = std::sqrt( forward * forward + left * left );
		if ( length < .001f )
		{
			return { forward, left };
		}
		const auto scaled = std::fmin( length, speed / 100.f );
		return { forward / length * scaled, left / length * scaled };
	}

	inline void desubtick_command( proto::base_usercmd_pb& base, bool grenade )
	{
		auto& moves = base.m_subtick_moves;
		int count = 0;
		if ( grenade )
		{
			for ( int i = 0; i < moves.m_current_size; ++i )
			{
				const auto* step = proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ i ] );
				if ( !( step->m_has_bits.bits[ 0 ] & 1 ) || !( step->m_button & 0x801 ) )
				{
					continue;
				}
				const auto button = step->m_button;
				const auto pressed = step->m_pressed;
				const auto when = step->m_when;
				auto* destination = proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ count++ ] );
				*destination = { };
				destination->set_button( button );
				destination->set_pressed( pressed );
				destination->set_when( when );
			}
		}
		moves.m_current_size = count;
	}
	inline void sort_command_steps( proto::repeated_ptr_field<proto::subtick_move_step>& moves )
	{

		for ( int i = 1; i < moves.m_current_size; ++i )
		{
			auto* value = moves.m_rep->elements[ i ];
			const auto when = proto::impl_ptr<proto::subtick_move_step>( value )->m_when;
			int j = i;
			while ( j > 0 &&
					proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ j - 1 ] )->m_when > when )
			{
				moves.m_rep->elements[ j ] = moves.m_rep->elements[ j - 1 ];
				--j;
			}
			moves.m_rep->elements[ j ] = value;
		}
	}
	inline bool replace_command_steps( proto::base_usercmd_pb& base, const command_layout& layout,
									   const command_functions& functions, std::uint64_t mask, unsigned fields,
									   std::span<const proto::subtick_move_step> steps )
	{
		auto& moves = base.m_subtick_moves;
		if ( ( !mask && !fields ) || steps.empty( ) || steps.size( ) > 64 || !repeated_valid( moves ) ||
			 moves.m_current_size > 64 )
		{
			return false;
		}
		for ( const auto& step : steps )
		{
			const auto bits = step.m_has_bits.bits[ 0 ];
			if ( !( bits & 4 ) || ( bits & ~( fields | 7u ) ) || ( ( bits & 1 ) && ( step.m_button & ~mask ) ) ||
				 !( ( ( bits & 1 ) && step.m_button ) || ( bits & fields ) ) || !std::isfinite( step.m_when ) ||
				 step.m_when < 0 || step.m_when > 1 )
			{
				return false;
			}
			const std::array<std::pair<unsigned, float>, 4> values{ { { 8, step.m_analog_forward_delta },
																	  { 16, step.m_analog_left_delta },
																	  { 32, step.m_pitch_delta },
																	  { 64, step.m_yaw_delta } } };
			for ( const auto& [ bit, value ] : values )
			{
				if ( ( bits & bit ) && !std::isfinite( value ) )
				{
					return false;
				}
			}
		}
		std::array<proto::subtick_move_step, 64> retained{ };
		int count = 0;
		for ( int i = 0; i < moves.m_current_size; ++i )
		{
			const auto raw = reinterpret_cast<std::uintptr_t>( moves.m_rep->elements[ i ] );
			if ( !raw || memory::safe_read<std::uintptr_t>( raw ) != layout.subtick_vtable )
			{
				return false;
			}
			auto step = memory::safe_read<proto::subtick_move_step>( raw + proto::message_impl_offset );
			if ( !step || !std::isfinite( step->m_when ) || step->m_when < 0 || step->m_when > 1.001f )
			{
				return false;
			}
			step->m_has_bits.bits[ 0 ] &= ~fields;
			if ( fields & 8 )
			{
				step->m_analog_forward_delta = 0;
			}
			if ( fields & 16 )
			{
				step->m_analog_left_delta = 0;
			}
			if ( fields & 32 )
			{
				step->m_pitch_delta = 0;
			}
			if ( fields & 64 )
			{
				step->m_yaw_delta = 0;
			}
			if ( step->m_has_bits.bits[ 0 ] & 1 )
			{
				step->m_button &= ~mask;
				if ( !step->m_button )
				{
					step->m_has_bits.bits[ 0 ] &= ~3u;
					step->m_pressed = false;
				}
			}
			if ( step->m_has_bits.bits[ 0 ] & ~6u )
			{
				retained[ count++ ] = *step;
			}
		}
		const auto needed = count + int( steps.size( ) );
		if ( needed > 64 )
		{
			return false;
		}
		const auto old_size = moves.m_current_size;
		while ( moves.m_current_size < needed )
		{
			if ( !acquire_command_step( moves, layout, functions ) )
			{
				moves.m_current_size = old_size;
				return false;
			}
		}
		for ( int i = 0; i < count; ++i )
		{
			*proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ i ] ) = retained[ i ];
		}
		for ( std::size_t i = 0; i < steps.size( ); ++i )
		{
			*proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ count + i ] ) = steps[ i ];
		}
		moves.m_current_size = needed;
		sort_command_steps( moves );
		return true;
	}
	inline std::uint64_t command_direction_buttons( std::uint64_t buttons, float forward, float left )
	{
		constexpr float deadzone = 1e-4f;
		auto value = buttons & ~std::uint64_t( 0x618 );
		if ( forward > deadzone )
		{
			value |= 8;
		}
		else if ( forward < -deadzone )
		{
			value |= 0x10;
		}
		if ( left > deadzone )
		{
			value |= 0x200;
		}
		else if ( left < -deadzone )
		{
			value |= 0x400;
		}
		return value;
	}

	inline bool set_command_movement( proto::base_usercmd_pb& base, const command_layout& layout,
									  const math::vector2& wanted )
	{
		for ( const auto value : { wanted.x, wanted.y } )
		{
			if ( !std::isfinite( value ) || std::abs( value ) > 450 )
			{
				return false;
			}
		}
		auto& moves = base.m_subtick_moves;
		if ( !repeated_valid( moves ) || moves.m_current_size > 32 )
		{
			return false;
		}
		std::array<proto::subtick_move_step, 32> retained{ };
		int count = 0;
		for ( int i = 0; i < moves.m_current_size; ++i )
		{
			const auto raw = reinterpret_cast<std::uintptr_t>( moves.m_rep->elements[ i ] );
			if ( !raw || memory::safe_read<std::uintptr_t>( raw ) != layout.subtick_vtable )
			{
				return false;
			}
			auto step = memory::safe_read<proto::subtick_move_step>( raw + proto::message_impl_offset );
			if ( !step )
			{
				return false;
			}
			step->m_has_bits.bits[ 0 ] &= ~0x18u;
			step->m_analog_forward_delta = 0;
			step->m_analog_left_delta = 0;
			if ( step->m_has_bits.bits[ 0 ] & 1 )
			{
				step->m_button &= ~std::uint64_t( 0x618 );
				if ( !step->m_button )
				{
					step->m_has_bits.bits[ 0 ] &= ~3u;
					step->m_pressed = false;
				}
			}
			if ( step->m_has_bits.bits[ 0 ] & ~6u )
			{
				retained[ count++ ] = *step;
			}
		}
		for ( int i = 0; i < count; ++i )
		{
			*proto::impl_ptr<proto::subtick_move_step>( moves.m_rep->elements[ i ] ) = retained[ i ];
		}
		moves.m_current_size = count;
		base.set_forwardmove( wanted.x );
		base.set_leftmove( wanted.y );
		sort_command_steps( moves );
		return true;
	}

} // namespace velocity::game
