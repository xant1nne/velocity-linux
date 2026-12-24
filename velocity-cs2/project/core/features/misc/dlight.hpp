
// ================================================================================
// Проверенные сурсы в боте @imguisource_bot
// Официальный канал: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй канал: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <cstdint>
#include <cmath>
namespace features::misc {
	struct dlight_options {
		bool enabled{};
		std::uint32_t color{};
		float radius{}, z_offset{};
	};
	[[nodiscard]] inline bool valid_dlight( const dlight_options& options )
	{
		return options.enabled && std::isfinite( options.radius ) && options.radius >= 1.f && options.radius <= 10000.f && std::isfinite( options.z_offset ) && std::abs( options.z_offset ) <= 1048576.f;
	}
	void update_dlight( const dlight_options& );
	void poll_dlight( );
}
