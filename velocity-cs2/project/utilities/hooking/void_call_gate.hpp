
// ================================================================================
// Все обновления тут:
// Бот: https://t.me/imguisource_bot
// Канал: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй: https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/hooking/instruction_byte.hpp>
#include <cstring>
#include <limits>
namespace hooking {

	class void_call_gate {
		instruction_byte byte_;

	public:
		[[nodiscard]] bool bind( const memory::module& owner, std::uintptr_t rva, std::uintptr_t target )
		{
			if ( rva > std::numeric_limits<std::uintptr_t>::max( ) - owner.base - 5 )
			{
				return false;
			}
			const auto site = owner.base + rva;
			const auto code = memory::safe_read<std::array<std::uint8_t, 5>>( site );
			if ( !code || ( *code )[ 0 ] != 0xe8 )
			{
				return false;
			}
			std::int32_t displacement{ };
			std::memcpy( &displacement, code->data( ) + 1, 4 );
			if ( site + 5 + displacement != target )
			{
				return false;
			}
			bool executable = false;
			for ( const auto& s : owner.segments )
			{
				if ( s.executable && target >= s.begin && target < s.end )
				{
					executable = true;
				}
			}
			return executable && byte_.bind( owner, rva, *code, 0, 0x3d );
		}
		[[nodiscard]] bool bound( ) const
		{
			return byte_.bound( );
		}
		[[nodiscard]] bool enabled( ) const
		{
			return byte_.enabled( );
		}
		[[nodiscard]] bool set_enabled( bool skip )
		{
			return byte_.set_enabled( skip );
		}
		[[nodiscard]] bool restore( )
		{
			return byte_.restore( );
		}
	};
} // namespace hooking
