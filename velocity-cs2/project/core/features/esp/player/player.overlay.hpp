
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/features/esp/visuals.hpp>
#include <core/settings.hpp>
#include <utilities/animation.hpp>
namespace velocity::game {
	class overlay {
	public:
		void on_render( xdraw::draw_list& draw_list );
		void reset( )
		{
			m_animations.clear( );
		}
		void draw_preview( xdraw::draw_list& draw_list, const bounds_data& bounds,
						   const settings::esp::player::overlay& cfg, bool visible, bool scoped,
						   const std::string& weapon, const std::vector<std::array<float, 4>>& skeleton );

	private:
		struct draw_offsets {
			float left{ };
			float top{ };
			float bottom{ };
		};

		struct info {
			std::uintptr_t controller{ };
			std::uintptr_t pawn{ };
			int health{ };
			int team{ };
			int money{ };
			int armor{ };
			int ping{ };
			float distance{ };
			bool is_other_team{ };
			bool is_visible{ };
			bool has_helmet{ };
			bool has_defuser{ };
			bool is_scoped{ };
			bool is_defusing{ };
			bool is_flashed{ };
			std::string name{ };
			std::array<bone_data, 27> bones{ };
			math::vector3 origin{ };

			struct {
				std::uintptr_t ptr{ };
				std::uintptr_t vdata{ };
				int ammo{ };
				int max_ammo{ };
				std::string name{ };

				[[nodiscard]] bool valid( ) const
				{
					return this->ptr && this->vdata;
				}
			} weapon{ };

			[[nodiscard]] bool valid( ) const
			{
				return this->controller && this->pawn && this->health > 0;
			}
		};

		void add_box( xdraw::draw_list& draw_list, const bounds_data& bounds,
					  const settings::esp::player::overlay::box& cfg, bool visible );
		void add_skeleton( xdraw::draw_list& draw_list, const info& info,
						   const settings::esp::player::overlay::skeleton& cfg, bool visible );
		void add_health_bar( xdraw::draw_list& draw_list, const bounds_data& bounds, const info& info,
							 const settings::esp::player::overlay::health_bar& cfg, draw_offsets& offsets );
		void add_ammo_bar( xdraw::draw_list& draw_list, const bounds_data& bounds, const info& info,
						   const settings::esp::player::overlay::ammo_bar& cfg, draw_offsets& offsets );
		void add_name( xdraw::draw_list& draw_list, const bounds_data& bounds, const info& info,
					   const settings::esp::player::overlay::name& cfg, draw_offsets& offsets );
		void add_weapon( xdraw::draw_list& draw_list, const bounds_data& bounds, const info& info,
						 const settings::esp::player::overlay::weapon& cfg, draw_offsets& offsets );
		void add_flags( xdraw::draw_list& draw_list, const bounds_data& bounds, const info& info,
						const settings::esp::player::overlay::info_flags& cfg, draw_offsets& offsets );
		void add_oof_arrow( xdraw::draw_list& draw_list, const info& info,
							const settings::esp::player::overlay::oof_arrow& cfg );

		struct animation_data {
			animation::spring health{ };
			animation::spring ammo{ };
			bool initialized{ false };
		};

		std::unordered_map<std::uintptr_t, animation_data> m_animations{ };
	};

} // namespace velocity::game