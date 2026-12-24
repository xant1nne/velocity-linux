
// ================================================================================
// Наш телеграм бот: t.me/imguisource_bot
// Наш канал ImGui Source: t.me/ImGui_Source_FIXNEY
// Второй канал shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
#include <array>
#include <cstdint>
#include <span>

namespace hooking {

	class instruction_byte {
	public:
		instruction_byte( ) = default;
		instruction_byte( const instruction_byte& ) = delete;
		instruction_byte& operator=( const instruction_byte& ) = delete;
		[[nodiscard]] bool bind( const memory::module&, std::uintptr_t instruction_rva,
								 std::span<const std::uint8_t> signature, std::size_t immediate,
								 std::uint8_t replacement );
		[[nodiscard]] bool set_enabled( bool );
		[[nodiscard]] bool restore( )
		{
			return set_enabled( false );
		}
		[[nodiscard]] bool bound( ) const
		{
			return address_ != 0;
		}
		[[nodiscard]] bool enabled( ) const
		{
			return enabled_;
		}

	private:
		std::uintptr_t address_{ }, page_{ };
		std::size_t page_size_{ }, length_{ }, immediate_{ };
		std::array<std::uint8_t, 16> signature_{ };
		std::uint8_t replacement_{ };
		bool enabled_{ }, writable_{ };
	};
} // namespace hooking
