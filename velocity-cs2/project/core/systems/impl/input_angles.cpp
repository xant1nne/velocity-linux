
// ================================================================================
// Сурс взят из бота @imguisource_bot
// Подпишись на ImGui Source: t.me/ImGui_Source_FIXNEY
// Подпишись на shit src 🧨: t.me/il2cpp_src
// ================================================================================

#include <core/systems/input_angles.hpp>
#include <algorithm>
#include <array>

namespace velocity::game {
	namespace {
		constexpr std::string_view getter_pattern = "48 8d 15 ? ? ? ? 85 f6 75 ? 8b 87 ? ? ? ? 48 8d 97 ? ? ? ? 85 c0 74 ? 83 e8 01 48 98 48 69 c0 ? ? ? ? 48 03 87 ? ? ? ? 48 8d 90 ? ? ? ? 48 89 d0 c3";
		constexpr std::string_view setter_pattern = "85 f6 75 ? 8b 87 ? ? ? ? 85 c0 75 ? 48 8b 02 48 89 87 ? ? ? ? 8b 42 08 89 87 ? ? ? ? c3";
		constexpr std::string_view record_pattern = "83 e8 01 48 8b 0a 48 98 48 69 c0 ? ? ? ? 48 03 87 ? ? ? ? 48 89 88 ? ? ? ? 8b 52 08 89 90 ? ? ? ? c3";
		constexpr std::string_view storage_pattern = "48 8d 05 ? ? ? ? 48 8b 08 80 b9 ? ? ? ? 00";
		std::uint32_t operand( std::span<const std::byte> bytes, std::size_t offset )
		{
			std::uint32_t value{};
			std::memcpy( &value, bytes.data( ) + offset, sizeof( value ) );
			return value;
		}
	}
	std::optional<input_angle_layout> decode_input_angle_layout( std::span<const std::byte> getter, std::span<const std::byte> setter, std::span<const std::byte> record, std::uintptr_t vtable )
	{
		if ( !vtable || getter.size( ) != 58 || setter.size( ) != 34 || record.size( ) != 39 ) return {};
		if ( memory::resolve_in_bytes( getter, getter_pattern, 1 ) != 1 || memory::resolve_in_bytes( setter, setter_pattern, 1 ) != 1 || memory::resolve_in_bytes( record, record_pattern, 1 ) != 1 ) return {};
		const input_angle_layout layout{ vtable, operand( getter, 20 ), operand( getter, 13 ), operand( getter, 43 ), operand( getter, 36 ), operand( getter, 50 ) };
		const auto aligned = []( std::uint32_t value, unsigned alignment ) { return value >= 8 && value < 0x100000 && value % alignment == 0; };
		if ( !aligned( layout.fallback, 4 ) || !aligned( layout.count, 4 ) || !aligned( layout.records, 8 ) || !aligned( layout.stride, 4 ) || !aligned( layout.record_angles, 4 ) ) return {};
		if ( layout.stride < sizeof( math::vector3 ) || layout.record_angles > layout.stride - sizeof( math::vector3 ) ) return {};
		// Independent getter/setter paths must describe the same fields and record ABI.
		if ( operand( setter, 6 ) != layout.count || operand( setter, 20 ) != layout.fallback || operand( setter, 29 ) != layout.fallback + 8 ) return {};
		if ( operand( record, 11 ) != layout.stride || operand( record, 18 ) != layout.records || operand( record, 25 ) != layout.record_angles || operand( record, 34 ) != layout.record_angles + 8 ) return {};
		return layout;
	}
	std::optional<input_angle_binding> discover_input_angles( const memory::module& module )
	{
		const auto find = [ & ]( std::string_view pattern ) { return memory::resolve_pattern( module.name + ":" + std::string( pattern ) ); };
		const auto getter = find( getter_pattern ), setter = find( setter_pattern ), record = find( record_pattern ), storage = find( storage_pattern );
		const auto code = [ & ]( std::uintptr_t address, std::size_t length ) {
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && segment.executable && address >= segment.begin && address < segment.end && length <= segment.end - address; } );
		};
		if ( !code( getter, 58 ) || !code( setter, 34 ) || !code( record, 39 ) || !code( storage, 17 ) ) return {};
		std::array<std::byte, 58> getter_bytes;
		std::array<std::byte, 34> setter_bytes;
		std::array<std::byte, 39> record_bytes;
		if ( !memory::copy_read( getter, getter_bytes.data( ), getter_bytes.size( ) ) || !memory::copy_read( setter, setter_bytes.data( ), setter_bytes.size( ) ) || !memory::copy_read( record, record_bytes.data( ), record_bytes.size( ) ) ) return {};
		const auto layout = decode_input_angle_layout( getter_bytes, setter_bytes, record_bytes, memory::find_vtable_by_rtti( module.base, "CCSGOInput" ) );
		const auto displacement = memory::safe_read<std::int32_t>( storage + 3 );
		if ( !layout || !displacement ) return {};
		const auto target = *displacement < 0 ? storage + 7 - std::uint64_t( -std::int64_t( *displacement ) ) : storage + 7 + std::uint64_t( *displacement );
		if ( !std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && segment.writable && target >= segment.begin && target < segment.end && sizeof( std::uintptr_t ) <= segment.end - target; } ) ) return {};
		return input_angle_binding{ target, *layout, getter, setter, record };
	}
}
