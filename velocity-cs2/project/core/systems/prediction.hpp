
// ================================================================================
// [Telegram] Bot: @imguisource_bot | Channel: @ImGui_Source_FIXNEY (ImGui Source) | Second: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <cstdint>
#include <optional>

namespace systems {
	class prediction {
	public:
		struct state {
			std::uint32_t flags{ };
			math::vector3 networked_velocity{ }, velocity{ }, origin{ }, networked_origin{ }, last_movement_impulses{ };
			float surface_friction{ }, stamina{ };
			math::vector3 setup_impulses{ };
			bool has_setup_impulses{ };
		};

		struct hull {
			math::vector3 mins{ }, maxs{ };
		};
		struct hulls {
			hull standing, ducked;
		};
		[[nodiscard]] static std::optional<hulls> movement_hulls( );

		struct layout {
			std::uint32_t service, scene, flags, velocity, origin, network, x, y, z, forward, left, up, friction, stamina, impulses, buttons;
		};
		[[nodiscard]] static std::optional<state> capture_prestate( std::uintptr_t pawn, std::uintptr_t movement_services, const layout& offsets );
		[[nodiscard]] static std::optional<state> capture_prestate( std::uintptr_t pawn,
																	std::uintptr_t movement_services );
	};
} // namespace systems
