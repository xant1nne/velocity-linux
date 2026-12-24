
// ================================================================================
// Проверенные сурсы в боте @imguisource_bot
// Официальный канал: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй канал: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once

#include <utilities/memory/memory.hpp>
#include <cstddef>
#include <limits>
#include <algorithm>
#include <span>
#include <unordered_set>

namespace features::esp::detail {

	inline constexpr std::size_t primitive_size{ 0x70 };
	inline constexpr std::size_t primitive_material_offset{ 0x20 };
	inline constexpr std::size_t primitive_material_copy_offset{ 0x28 };
	inline constexpr std::size_t primitive_color_offset{ 0x50 };
	inline constexpr std::size_t primitive_draw_order_offset{ 0x58 };
	inline constexpr std::size_t primitive_flags_offset{ 0x62 };
	inline constexpr std::uint16_t primitive_draw_last{ 0x8 };

	struct mesh_primitive
	{
		std::byte pad_00[ 0x18 ]{};
		std::uintptr_t scene_object{};
		std::uintptr_t material{};
		std::uintptr_t material_copy{};
		std::byte pad_30[ 0x20 ]{};
		std::uint32_t color{};
		float opacity{};
		std::int32_t draw_order{};
		std::byte pad_5c[ 0x6 ]{};
		std::uint16_t flags{};
		std::uint16_t flags_2{};
		std::byte pad_66[ 0xA ]{};
	};

	static_assert( sizeof( mesh_primitive ) == primitive_size );
	static_assert( offsetof( mesh_primitive, material ) == primitive_material_offset );
	static_assert( offsetof( mesh_primitive, material_copy ) == primitive_material_copy_offset );
	static_assert( offsetof( mesh_primitive, color ) == primitive_color_offset );
	static_assert( offsetof( mesh_primitive, draw_order ) == primitive_draw_order_offset );
	static_assert( offsetof( mesh_primitive, flags ) == primitive_flags_offset );

	// GeneratePrimitives writes to a fixed array and then a separate overflow
	// array. Treating the two as one allocation corrupts renderer memory.
	struct primitive_output_buffer
	{
		std::uintptr_t fixed_data{};
		std::int32_t fixed_capacity{};
		std::int32_t fixed_count{};
		std::int32_t overflow_count{};
		std::uint32_t reserved_14{};
		std::uintptr_t overflow_data{};
		std::int32_t overflow_capacity{};
		std::uint32_t overflow_allocation_flags{};

		[[nodiscard]] int count() const noexcept
		{
			if ( fixed_count < 0 || overflow_count < 0 ||
				fixed_capacity < 0 || overflow_capacity < 0 ||
				fixed_count > fixed_capacity ||
				overflow_count > overflow_capacity ||
				( fixed_count && !fixed_data ) ||
				( overflow_count && !overflow_data ) ) {
				return -1;
			}

			constexpr auto sane_primitive_limit{ 1 << 20 };
			if ( fixed_count > sane_primitive_limit - overflow_count ) {
				return -1;
			}

			return fixed_count + overflow_count;
		}

		[[nodiscard]] std::uintptr_t at( int index ) const noexcept
		{
			const auto total = this->count();
			if ( index < 0 || total < 0 || index >= total ) {
				return 0;
			}

			if ( index < fixed_count ) {
				const auto offset = static_cast<std::size_t>( index ) * primitive_size;
				return fixed_data <= std::numeric_limits<std::uintptr_t>::max( ) - offset - primitive_size ? fixed_data + offset : 0;
			}

			const auto offset = static_cast<std::size_t>( index - fixed_count ) * primitive_size;
			return overflow_data <= std::numeric_limits<std::uintptr_t>::max( ) - offset - primitive_size ? overflow_data + offset : 0;
		}
	};

	static_assert( sizeof( primitive_output_buffer ) == 0x28 );
	static_assert( offsetof( primitive_output_buffer, fixed_count ) == 0xC );
	static_assert( offsetof( primitive_output_buffer, overflow_count ) == 0x10 );
	static_assert( offsetof( primitive_output_buffer, overflow_data ) == 0x18 );

	[[nodiscard]] inline std::optional<primitive_output_buffer> read_primitive_buffer(
		std::uintptr_t address )
	{
		if ( !address ) {
			return std::nullopt;
		}

		const auto result = memory::safe_read<primitive_output_buffer>( address );
		if ( !result || result->count() < 0 ) {
			return std::nullopt;
		}

		return result;
	}

	[[nodiscard]] inline std::uint32_t combine_primitive_alpha( std::uint32_t color, std::uint32_t original ) noexcept
	{
		const auto alpha=((color>>24)*(original>>24)+127u)/255u;
		return (color&0x00ffffffu)|(alpha<<24);
	}
	[[nodiscard]] inline bool replace_primitive( std::uintptr_t primitive, std::uintptr_t material, std::uint32_t color,
		bool preserve_alpha = false )
	{
		if ( !primitive || !material ) return false;
		auto value = memory::safe_read<mesh_primitive>( primitive );
		if ( !value ) return false;
		value->material = value->material_copy = material;
		value->color = preserve_alpha ? combine_primitive_alpha(color,value->color) : color;
		return memory::safe_write( primitive, *value );
	}
	struct primitive_style { std::uintptr_t material; std::uint32_t color; int priority; bool ignore_alpha{}; };
	inline bool sort_chams( std::span<mesh_primitive> primitives, std::span<const primitive_style> styles,
		const std::unordered_set<std::uintptr_t>* backtrack = nullptr )
	{
		const auto priority = [&]( const mesh_primitive& primitive ) {
			int result = 0;
			for ( const auto& style : styles )
				if ( primitive.material == style.material && (primitive.color == style.color ||
					(style.ignore_alpha && (primitive.color&0x00ffffffu)==(style.color&0x00ffffffu))) ) result = std::max( result, style.priority );
			return result;
		};
		const auto historical = [&]( const auto& p ) { return backtrack && backtrack->contains( p.scene_object ); };
		const bool has_history = std::any_of( primitives.begin( ), primitives.end( ), historical );
		if ( !has_history && std::none_of( primitives.begin( ), primitives.end( ), [&]( const auto& p ) { return priority( p ) != 0; } ) ) return false;
		const auto live = has_history ? std::stable_partition( primitives.begin( ), primitives.end( ), historical ) : primitives.begin( );
		const auto secondary = std::stable_partition( live, primitives.end( ), [&]( const auto& p ) { return priority( p ) == 0; } );
		const auto primary = std::stable_partition( secondary, primitives.end( ), [&]( const auto& p ) { return priority( p ) == 1; } );
		std::stable_partition( primary, primitives.end( ), [&]( const auto& p ) { return priority( p ) == 2; } );
		return true;
	}
}
