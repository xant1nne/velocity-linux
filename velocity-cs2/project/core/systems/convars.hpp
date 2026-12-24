
// ================================================================================
// Источник: @imguisource_bot | ImGui Source: @ImGui_Source_FIXNEY | shit src 🧨: @il2cpp_src
// ================================================================================

#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
namespace velocity::game {

	struct convar_ref {
		std::uintptr_t registry{ }, storage{ }, record{ }, name{ };
		std::uint16_t index{ }, generation{ };
		std::int16_t type{ -1 };
		bool operator==( const convar_ref& ) const = default;
		[[nodiscard]] std::optional<bool> boolean( ) const;
		[[nodiscard]] std::optional<std::uint64_t> flags( ) const;
		[[nodiscard]] bool set_flags( std::uint64_t flags ) const;
		[[nodiscard]] bool set_boolean( bool ) const;
		[[nodiscard]] bool set_integer( int ) const;
		[[nodiscard]] std::optional<int> integer( ) const;
		[[nodiscard]] std::optional<float> real( ) const;
	};

	class boolean_override {
	public:
		[[nodiscard]] bool apply( const convar_ref&, std::optional<bool> forced );

	private:
		convar_ref owner_{ };
		std::optional<bool> original_, applied_;
	};
	void apply_render_convar_removals( bool remove_skybox );
	void apply_fps_boost_convars( bool enabled );
	[[nodiscard]] std::vector<convar_ref> find_convars( std::uintptr_t registry,
														std::span<const std::string_view> names );
	struct convar_frame {
		std::optional<int> game_type, game_mode;
		std::optional<float> zoom_sensitivity, jump_impulse;
		std::optional<bool> quantized_movement;
		std::optional<bool> weapon_accuracy_nospread;
		std::optional<float> acceleration, friction, stop_speed;
		std::optional<float> gravity, standable_normal, jump_spam_penalty;
		std::optional<bool> auto_bunnyhopping, unlimited_bunnyhopping, subtick_movement_angles;
		std::optional<float> air_acceleration, air_max_wishspeed, max_speed, stamina_recovery;
		std::optional<bool> accelerate_use_weapon_speed;
		std::optional<float> molotov_max_slope;
		std::optional<float> damage_scale_ct_head, damage_scale_t_head, damage_scale_ct_body, damage_scale_t_body;
#if defined(VELOCITY_DEVELOPMENT)
		std::optional<float> stamina_land_cost, stamina_jump_cost, bhop_time_window;
#endif
		[[nodiscard]] bool team_mode( ) const
		{
			return !game_type || !game_mode ||
				   !( ( *game_type == 1 && *game_mode == 2 ) || ( *game_type == 2 && *game_mode == 0 ) );
		}
		[[nodiscard]] bool deathmatch( ) const
		{
			return game_type && game_mode && *game_type == 1 && *game_mode == 2;
		}
	};

	[[nodiscard]] convar_ref player_name_convar( );
	void poll_convars( );
	[[nodiscard]] convar_frame latest_convars( );
} // namespace velocity::game
