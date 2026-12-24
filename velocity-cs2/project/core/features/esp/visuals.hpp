
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <core/systems/entities.hpp>
#include <string>
#include <cmath>
#include <vector>
namespace velocity::game {
	struct bone_data {
		math::vector3 position{ };
		float scale{ };
		math::quaternion rotation{ };
	};

	struct bounds_data {
		math::vector2 min{ }, max{ };
		bool valid{ };
		float width( ) const
		{
			return max.x - min.x;
		}
		float height( ) const
		{
			return max.y - min.y;
		}
	};
	struct camera_frame {
		math::matrix4x4 matrix{ };
		math::vector3 origin{ }, angles{ }, local_origin{ };
		bool valid{ };
		struct projection {
			math::vector2 screen{ };
			float w{ };
			bool on_screen{ };
		};
		projection project_full( const math::vector3& p ) const;
		math::vector2 project( const math::vector3& p ) const;
		static bool projection_valid( const math::vector2& p )
		{
			return std::isfinite( p.x ) && std::isfinite( p.y );
		}
	};
	inline camera_frame visual_camera;
	struct player_frame {
		std::uint32_t controller{ }, pawn{ };
		int health{ }, team{ }, money{ }, armor{ }, ping{ };
		bool helmet{ }, defuser{ }, scoped{ }, defusing{ }, flashed{ }, visible{ };
		std::string name;
		math::vector3 origin{ }, mins{ }, maxs{ };
		std::array<bone_data, 27> bones{ };
		struct {
			std::uint32_t handle{ };
			int ammo{ }, max_ammo{ };
			std::string name;
		} weapon;
	};
	struct item_frame {
		std::uint32_t handle{ }, group{ };
		math::vector3 origin{ };
		float distance{ };
		std::string name;
	};
	[[nodiscard]] std::optional<item_frame> read_world_item( const entity_view&, const entity_record&,
															 std::uintptr_t client, const math::vector3& camera );

	void update_visuals( );
	[[nodiscard]] const std::vector<player_frame>& player_frames( );
	bounds_data project_bounds( const player_frame& player );
	bool visuals_active( );
	void draw_game_visuals( );
} // namespace velocity::game
