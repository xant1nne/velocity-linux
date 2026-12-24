
// ================================================================================
// Telegram Hub: @imguisource_bot / ImGui Source @ImGui_Source_FIXNEY / shit src 🧨 @il2cpp_src
// ================================================================================

#pragma once

#include <pch/platform.hpp>
#include <locale.h>
#include <wctype.h>

namespace utf8_text {
	inline char32_t next( std::string_view text, std::size_t& index )
	{
		const auto first = static_cast<unsigned char>( text[ index++ ] );
		if ( first < 0x80 )
		{
			return first;
		}

		const std::size_t count = first < 0xc0 || first >= 0xf8 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
		if ( count == 0 || count > text.size( ) - index )
		{
			return U'\ufffd';
		}

		char32_t cp = first & ( ( 1u << ( 6 - count ) ) - 1 );
		for ( std::size_t i = 0; i < count; ++i )
		{
			const auto byte = static_cast<unsigned char>( text[ index ] );
			if ( ( byte & 0xc0 ) != 0x80 )
			{
				return U'\ufffd';
			}

			++index;
			cp = ( cp << 6 ) | ( byte & 0x3f );
		}

		const auto minimum = count == 1 ? 0x80u : count == 2 ? 0x800u : 0x10000u;
		if ( cp < minimum || cp > 0x10ffff || ( cp >= 0xd800 && cp <= 0xdfff ) )
		{
			return U'\ufffd';
		}

		return cp;
	}

	inline std::string from_wide( std::wstring_view text )
	{
		std::string result;
		for ( const auto value : text )
		{
			char out[ 4 ];
			const auto size = encode_utf8( static_cast<char32_t>( value ), out );
			if ( size )
			{
				result.append( out, size );
			}
		}

		return result;
	}

	inline std::wstring to_wide( std::string_view text )
	{
		std::wstring result;
		for ( std::size_t i = 0; i < text.size( ); )
		{
			result.push_back( static_cast<wchar_t>( next( text, i ) ) );
		}

		return result;
	}

	inline std::string lower( std::string_view text )
	{
		struct unicode_locale {
			locale_t value = newlocale( LC_CTYPE_MASK, "C.UTF-8", nullptr );

			~unicode_locale( )
			{
				if ( value )
				{
					freelocale( value );
				}
			}
		};

		static const unicode_locale locale;
		std::string result;
		for ( std::size_t i = 0; i < text.size( ); )
		{
			auto cp = next( text, i );
			if ( locale.value )
			{
				cp = static_cast<char32_t>( towlower_l( cp, locale.value ) );
			}
			else if ( ( cp >= U'A' && cp <= U'Z' ) || ( cp >= U'\u0410' && cp <= U'\u042f' ) )
			{
				cp += 32;
			}
			else if ( cp == 0x401 )
			{
				cp = 0x451;
			}

			char out[ 4 ];
			const auto size = encode_utf8( cp, out );
			if ( size )
			{
				result.append( out, size );
			}
		}

		return result;
	}
}
