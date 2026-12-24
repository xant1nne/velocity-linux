
// ================================================================================
// Bot: @imguisource_bot | TG: @ImGui_Source_FIXNEY & @il2cpp_src
// ================================================================================

#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace features::misc {
	class duckpeek_camera_tracker {
		std::uint32_t pawn_{ 0xffffffffu };
		float standing_{ 64.f };
		bool recovering_{};
	public:
		void reset() { pawn_ = 0xffffffffu; standing_ = 64.f; recovering_ = false; }
		std::optional<float> update( std::uint32_t pawn, bool enabled, float height )
		{
			if ( pawn == 0xffffffffu || !std::isfinite( height ) || height < 0.f || height > 100.f ) return {};
			if ( pawn_ != pawn ) { reset(); pawn_ = pawn; }
			if ( height > 60.f && height < 80.f ) standing_ = std::max( standing_, height );
			if ( enabled ) recovering_ = true;
			const auto delta = std::clamp( standing_ - height, 0.f, 36.f );
			if ( !enabled && recovering_ && delta <= .25f ) recovering_ = false;
			return recovering_ ? delta : 0.f;
		}
	};
}
