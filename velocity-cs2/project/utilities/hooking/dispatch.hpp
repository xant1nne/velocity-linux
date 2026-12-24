
// ================================================================================
// Source provider: @imguisource_bot
// Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Channel: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
#include <atomic>
namespace hooking {

	class dispatch {
	public:
		dispatch( ) = default;
		dispatch( const dispatch& ) = delete;
		dispatch& operator=( const dispatch& ) = delete;
		~dispatch( );
		[[nodiscard]] bool install( const memory::module& owner, std::uintptr_t slot_rva, std::uintptr_t replacement );

		[[nodiscard]] bool install_external( const memory::module& owner, std::uintptr_t slot_rva,
											 std::uintptr_t expected, std::uintptr_t replacement );

		[[nodiscard]] bool install_readonly( const memory::module& owner, std::uintptr_t slot_rva,
											 std::uintptr_t expected, std::uintptr_t replacement );
		[[nodiscard]] bool reset( );
		[[nodiscard]] std::uintptr_t original( ) const
		{
			return original_.load( std::memory_order_acquire );
		}
		[[nodiscard]] bool active( ) const
		{
			return slot_ != 0;
		}

	private:
		std::atomic<std::uintptr_t> original_{ };
		std::uintptr_t slot_{ }, replacement_{ }, readonly_page_{ };
		std::size_t readonly_size_{ };
		void* hold_{ };
	};
} // namespace hooking
