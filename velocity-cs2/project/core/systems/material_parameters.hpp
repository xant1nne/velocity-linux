
// ================================================================================
// Сурс взят из бота @imguisource_bot
// Подпишись на ImGui Source: t.me/ImGui_Source_FIXNEY
// Подпишись на shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/addresses/material_data.hpp>
#include <utilities/memory/memory.hpp>
#include <array>
#include <bit>
#include <cstring>

namespace velocity::game {
	inline bool exposure_parameter( std::uintptr_t name )
	{
		constexpr std::array<std::string_view, 2> keys{ "g_flBrightnessExposureBias", "g_flRenderOnlyExposureBias" };
		std::array<char, 32> text{ };
		for ( auto key : keys )
		{
			if ( memory::copy_read( name, text.data( ), key.size( ) + 1 ) && !text[ key.size( ) ] &&
				 std::memcmp( text.data( ), key.data( ), key.size( ) ) == 0 )
			{
				return true;
			}
		}
		return false;
	}

	template <typename Getter>
	float material_float_with_skybox_fog_option( Getter get, std::uintptr_t material, const char* name,
												float fallback, bool remove_fog )
	{
		if ( !remove_fog || !exposure_parameter( reinterpret_cast<std::uintptr_t>( name ) ) )
			return get( material, name, fallback );

		// The native getter returns the fallback unchanged if the material lacks this parameter.
		constexpr auto missing_bits = std::uint32_t{ 0x7fc0a591 };
		constexpr auto missing = std::bit_cast<float>( missing_bits );
		const auto value = get( material, name, missing );
		return std::bit_cast<std::uint32_t>( value ) == missing_bits ? fallback : -6.f;
	}
} // namespace velocity::game
