
// ================================================================================
// Release channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Second channel: t.me/il2cpp_src (shit src 🧨)
// Telegram bot: t.me/imguisource_bot
// ================================================================================

#pragma once
#include <cstdint>
#include <span>
#include <string_view>
namespace hooks {
	struct resource_layout {
		std::uint32_t name_flags{}, name{}, async{}, cancel{}, executor{}, offset{}, length{}, buffer{}, capacity{}, bytes{};
	};
	struct resource_reader {
		std::uintptr_t request_vtable{ }, async_vtable{ };
		void* ( *allocate )( std::uintptr_t, std::size_t, const char* ){ };
		void ( *release )( std::uintptr_t, void* ){ };
		void ( *complete )( std::uintptr_t, int ){ };
		std::uint32_t job_offset{ };
		resource_layout layout{ };
	};
	class utility {
	public:
		[[nodiscard]] static bool initialize( );
		[[nodiscard]] static std::span<const unsigned char> embedded_particle( std::string_view name );
		[[nodiscard]] static bool supply_resource( std::uintptr_t request, const resource_reader& reader );
	};
} // namespace hooks
