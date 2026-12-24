
// ================================================================================
// TG Bot: t.me/imguisource_bot
// Main Channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Reserve Channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once
#include <array>
#include <cstdint>
namespace features::esp {
	struct glow_style {
		bool enabled{};
		std::uint32_t color{};
		bool operator==( const glow_style& ) const = default;
	};
	struct glow_options {
		std::array<glow_style, 12> targets{};
		std::uint32_t pawn{};
		int team{};
		bool team_mode{ true }, thirdperson{};
		bool operator==( const glow_options& ) const = default;
	};
	[[nodiscard]] constexpr int player_glow_target( bool local, bool enemy, bool dead, bool thirdperson )
	{
		return local && !dead && !thirdperson ? -1 : ( local ? 2 : enemy ? 0 : 1 ) + ( dead ? 3 : 0 );
	}
	void update_glow( const glow_options& );
	void poll_glow( );
}
