
// ================================================================================
// Source provider: @imguisource_bot
// Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Channel: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <utilities/cstypes.hpp>
#include <cmath>
#include <cstdint>
#include <optional>

namespace features::combat {
	class quickpeek_logic {
		std::optional<math::vector3> anchor_;
		std::uint64_t previous_buttons_{};
		bool returning_{};
	public:
		struct input { bool enabled{}, valid{}, on_key{}, on_ground{}, shot{}; std::uint64_t physical_buttons{}; math::vector3 origin{}, velocity{}; float yaw{}; };
		struct output { bool active{}, returning{}; math::vector3 anchor{}; std::optional<math::vector2> movement; };
		void reset() { anchor_.reset(); previous_buttons_=0; returning_=false; }
		output update(const input& in) {
			constexpr auto movement=cstypes::command_buttons::in_forward|cstypes::command_buttons::in_back|cstypes::command_buttons::in_moveleft|cstypes::command_buttons::in_moveright;
			if (!in.enabled || !in.valid || !std::isfinite(in.origin.x) || !std::isfinite(in.origin.y) || !std::isfinite(in.origin.z) ||
				!std::isfinite(in.velocity.x) || !std::isfinite(in.velocity.y) || !std::isfinite(in.yaw)) { reset(); return {}; }
			const auto buttons=in.physical_buttons & movement;
			if (!anchor_) { anchor_=in.origin; previous_buttons_=buttons; return {true,false,*anchor_,{}}; }
			const auto delta=*anchor_-in.origin; const auto distance=delta.length_2d(), speed=in.velocity.length_2d();
			if (in.on_key) { if (buttons) returning_=false; else if (distance>=5.f) returning_=true; }
			if (returning_ && (buttons & ~previous_buttons_)) returning_=false;
			std::optional<math::vector2> wish;
			if (returning_ && in.on_ground) {
				if (distance<5.f && speed<15.f) returning_=false;
				else {
					auto direction=distance<speed*.1f && speed>15.f ? -in.velocity : delta;
					const float length=direction.length_2d();
					if (length>.001f) { direction.x/=length; direction.y/=length; direction.z=0;
						math::vector3 forward{}, right{}; math::helpers::angle_vectors_2d(in.yaw,forward,right);
						wish=math::vector2{forward.dot(direction),right.dot(direction)}; }
				}
			}
			if (!in.on_key && in.shot) returning_=true;
			previous_buttons_=buttons;
			return {true,returning_,*anchor_,wish};
		}
	};
}
