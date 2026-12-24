
// ================================================================================
// Community links:
// - @imguisource_bot
// - @ImGui_Source_FIXNEY (ImGui Source)
// - @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
namespace hooking {

	class vtable {
	public:
		vtable( ) = default;
		vtable( const vtable& ) = delete;
		vtable& operator=( const vtable& ) = delete;
		~vtable( );
		[[nodiscard]] bool attach( std::uintptr_t object, std::size_t slots );
		[[nodiscard]] bool replace( std::size_t slot, std::uintptr_t function );
		[[nodiscard]] std::uintptr_t original( std::size_t slot ) const;
		[[nodiscard]] bool reset( );
		[[nodiscard]] bool active( ) const
		{
			return m_object != 0;
		}

	private:
		std::uintptr_t m_object{ }, m_original{ }, m_table{ };
		void* m_mapping{ };
		std::size_t m_slots{ }, m_bytes{ };
	};
} // namespace hooking
