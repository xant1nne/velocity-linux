
// ================================================================================
// -----------------[ TELEGRAM SOURCE ]-----------------
// * BOT:     t.me/imguisource_bot
// * CHANNEL: t.me/ImGui_Source_FIXNEY (ImGui Source)
// * CH 2:    t.me/il2cpp_src (shit src 🧨)
// -----------------------------------------------------
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <core/settings.hpp>
#include <external/xdraw/xdraw.hpp>
#include <span>
#include <unordered_map>
namespace velocity::game {
	class inferno_overlay {
		struct inferno_state {
			std::array<float, 64 * 15> current_radii{ };
			std::vector<math::vector3> last_world_points;
			float fade_alpha{ };
			bool was_active{ };
			std::chrono::steady_clock::time_point spawn_time{ };
			math::vector3 last_avg_pos{ };
		};
		std::unordered_map<std::uint32_t, inferno_state> m_inferno_states;
		void add_inferno( xdraw::draw_list&, xdraw::draw_list&, const inferno_frame&,
						  const settings::esp::projectile::overlay::infernos& );
		void add_indicator( xdraw::draw_list&, float, float, float, bool, float, float, bool,
							const settings::esp::projectile::overlay::indicator::group& );

	public:
		void draw( xdraw::draw_list&, xdraw::draw_list&, std::span<const inferno_frame> );
		void clear( )
		{
			m_inferno_states.clear( );
		}
		[[nodiscard]] std::size_t size( ) const
		{
			return m_inferno_states.size( );
		}
	};
	void draw_infernos( xdraw::draw_list&, xdraw::draw_list&, std::span<const inferno_frame> );
	void reset_infernos( );
	void clear_infernos( );
} // namespace velocity::game
