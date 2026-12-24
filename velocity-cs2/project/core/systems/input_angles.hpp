
// ================================================================================
// Telegram Hub: @imguisource_bot / ImGui Source @ImGui_Source_FIXNEY / shit src 🧨 @il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/debug_log.hpp>
#include <cmath>
#include <limits>
namespace velocity::game {
	struct input_angle_layout {
		std::uintptr_t vtable{ };
		std::uint32_t fallback{ }, count{ }, records{ }, stride{ }, record_angles{ };
	};

	struct input_angle_binding {
		std::uintptr_t storage{};
		input_angle_layout layout;
		std::uintptr_t getter{}, setter{}, record_writer{};
	};
	[[nodiscard]] std::optional<input_angle_layout> decode_input_angle_layout( std::span<const std::byte> getter, std::span<const std::byte> setter, std::span<const std::byte> record, std::uintptr_t vtable );
	[[nodiscard]] std::optional<input_angle_binding> discover_input_angles( const memory::module& module );

	inline std::optional<math::vector3> read_input_angles_object( std::uintptr_t input,
																  const input_angle_layout& layout )
	{
		if ( !input || !layout.vtable || !layout.fallback || !layout.count || !layout.records ||
			 layout.stride < sizeof( math::vector3 ) || layout.record_angles > layout.stride - sizeof( math::vector3 ) )
		{
			return { };
		}
		if ( !input || memory::safe_read<std::uintptr_t>( input ) != layout.vtable )
		{
			return { };
		}
		auto address = [ & ]( std::uintptr_t object, std::size_t offset ) -> std::uintptr_t {
			return object && offset <= std::numeric_limits<std::uintptr_t>::max( ) - object ? object + offset : 0;
		};
		const auto count = memory::safe_read<int>( address( input, layout.count ) );
		if ( !count || *count < 0 || *count > 4096 )
		{
			return { };
		}
		std::uintptr_t records = 0, source = address( input, layout.fallback );
		if ( *count )
		{
			records = memory::safe_read<std::uintptr_t>( address( input, layout.records ) ).value_or( 0 );
			if ( !records || records % alignof( float ) )
			{
				return { };
			}
			source = address( records, std::size_t( *count - 1 ) * layout.stride + layout.record_angles );
		}
		const auto angles = memory::safe_read<math::vector3>( source );
		if ( !angles || !std::isfinite( angles->x ) || !std::isfinite( angles->y ) || !std::isfinite( angles->z ) ||
			 angles->length_sqr( ) > 1e12f )
		{
			return { };
		}
		if ( memory::safe_read<std::uintptr_t>( input ) != layout.vtable ||
			 memory::safe_read<int>( address( input, layout.count ) ) != count ||
			 ( *count && memory::safe_read<std::uintptr_t>( address( input, layout.records ) ) != records ) )
		{
			return { };
		}
		return angles;
	}
	inline std::optional<math::vector3> read_input_angles( std::uintptr_t storage, const input_angle_layout& layout )
	{
		const auto input = memory::safe_read<std::uintptr_t>( storage ).value_or( 0 );
		const auto angles = read_input_angles_object( input, layout );
		return memory::safe_read<std::uintptr_t>( storage ) == input ? angles : std::nullopt;
	}

	// CCSGOInput's setter has two paths. Index zero updates fallback angles when
	// there is no active record, and updates the last active record otherwise.
	// The discovered record_writer address points into the latter branch, not to
	// a callable function entry, so call the verified setter entry only while a
	// live record is present.
	inline bool write_shot_input_angles( const input_angle_binding& binding, std::uintptr_t input,
		const math::vector3& angles )
	{
		const auto fail = [ & ]( const char* reason, int count = -1 ) {
			
			return false;
		};
		if ( !input || !binding.setter || !binding.layout.vtable ||
			memory::safe_read<std::uintptr_t>( input ) != binding.layout.vtable )
		{
			return fail( "invalid_input_or_vtable" );
		}
		const auto count = memory::safe_read<int>( input + binding.layout.count );
		if ( !count || *count <= 0 || *count > 4096 )
		{
			return fail( "no_active_record", count.value_or( -1 ) );
		}
		if ( !std::isfinite( angles.x ) || !std::isfinite( angles.y ) || !std::isfinite( angles.z ) ||
			angles.length_sqr( ) > 1e12f )
		{
			return fail( "invalid_angles", *count );
		}
		// The setter accepts slot zero. Its internal count, not this argument,
		// selects the active-record branch.
		auto setter = reinterpret_cast<void ( * )( std::uintptr_t, int, const math::vector3* )>( binding.setter );
		setter( input, 0, &angles );
		const auto written = read_input_angles_object( input, binding.layout );
		const bool result = written && std::abs( written->x - angles.x ) < 0.001f &&
			std::abs( written->y - angles.y ) < 0.001f;
		
		return result;
	}
} // namespace velocity::game
