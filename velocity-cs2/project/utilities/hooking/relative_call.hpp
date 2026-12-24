
// ================================================================================
// Shared via @imguisource_bot
// Follow ImGui Source: https://t.me/ImGui_Source_FIXNEY
// Follow shit src 🧨: https://t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
#include <array>
namespace hooking {

	class relative_call {
	public:
		relative_call( ) = default;
		relative_call( const relative_call& ) = delete;
		relative_call& operator=( const relative_call& ) = delete;
		~relative_call( );
		[[nodiscard]] bool bind( const memory::module&, std::uintptr_t rva, std::uintptr_t expected_target,
								 std::uintptr_t replacement );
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
		[[nodiscard]] std::uintptr_t original( ) const
		{
			return original_;
		}

	private:
		std::uintptr_t address_{ }, original_{ }, page_{ };
		std::size_t page_size_{ };
		std::int32_t before_{ }, after_{ };
		bool enabled_{ }, writable_{ }, wide_{ }, locked_operand_{ };
		std::uintptr_t word_address_{ };
		std::array<std::uint64_t, 2> before_word_{ }, after_word_{ };
		void* bridge_{ };
		void* hold_{ };
	};
} // namespace hooking
