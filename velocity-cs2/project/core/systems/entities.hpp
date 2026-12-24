
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <utilities/math/math.hpp>
namespace velocity::game {
	void poll_entity_bindings( );
	void poll_entity_lifecycle( );
	[[nodiscard]] std::uintptr_t current_entity_system( );
	[[nodiscard]] std::uint64_t entity_generation( );
	struct entity_record {
		std::uintptr_t object{ }, identity{ };
		std::uint32_t handle{ };
	};
	struct entity_layout {
		std::uint32_t chunks_offset{}, chunks_count{}, chunk_shift{}, index_mask{}, entry_size{}, handle_offset{}, maximum_index{};
	};
	class entity_view {
	public:
		explicit entity_view( std::uintptr_t system );
		entity_view( std::uintptr_t system, const entity_layout& layout );
		[[nodiscard]] std::optional<entity_record> by_index( int index ) const;
		[[nodiscard]] std::optional<entity_record> by_handle( std::uint32_t handle ) const;
		[[nodiscard]] std::uint32_t handle_index( std::uint32_t handle ) const { return handle & layout_.index_mask; }
		[[nodiscard]] bool valid( ) const
		{
			return valid_;
		}
		[[nodiscard]] std::vector<entity_record> records( ) const;
		[[nodiscard]] std::array<entity_record, 64> player_slots( ) const;

	private:
		[[nodiscard]] std::optional<entity_record> at( std::uint32_t index ) const;
		std::array<std::uintptr_t, 64> chunks_{ };
		entity_layout layout_;
		bool valid_{ };
	};
	struct player_layout {
		std::uintptr_t controller_vtable{ }, pawn_vtable{ };
		std::uint32_t local{ }, pawn_handle{ }, health{ }, life_state{ }, team{ }, velocity{ }, scoped{ }, spotted{ };
		std::uint32_t observer_pawn{ }, observer_services{ }, observer_target{ }, pawn_controller{ };
	};
	struct local_player {
		std::uint32_t controller_handle{ }, pawn_handle{ };
		int health{ };
		std::uint8_t team{ }, life_state{ };
		bool scoped{ };
		math::vector3 velocity{ };
		std::uint8_t view_team{ };
		std::uint32_t observer_handle{ }, observer_controller_handle{ };
		bool team_mode{ true }, in_cinematic{ };
		int game_phase{ -1 };
		bool in_freezetime{ };
		std::optional<float> current_time;
		std::optional<float> round_start;
		[[nodiscard]] bool other_team( int other ) const
		{
			return !team_mode || view_team != other;
		}
		[[nodiscard]] bool alive( ) const
		{
			return health > 0 && life_state == 0;
		}
		[[nodiscard]] std::uint32_t view_pawn( ) const
		{
			return observer_handle ? observer_handle : pawn_handle;
		}
		[[nodiscard]] std::uint64_t identity( ) const
		{
			return ( std::uint64_t( controller_handle ) << 32 ) | pawn_handle;
		}
	};
	struct spectator_frame {
		std::uint32_t controller{ };
		std::uint64_t steam_id{ };
		std::string name;
	};
	struct spectator_layout {
		std::uintptr_t controller_vtable{ }, pawn_vtable{ };
		std::uint32_t pawn_handle{ }, observer_pawn{ }, observer_services{ }, observer_target{ }, alive{ }, name{ },
			steam_id{ };
	};
	[[nodiscard]] std::vector<spectator_frame> read_spectators( const entity_view&, const spectator_layout&,
																const local_player& );
	struct projectile_frame {
		std::uint32_t handle{ }, group{ };
		math::vector3 origin{ };
		float distance{ };
		bool detonated{ }, smoke_active{ };
		int effect_tick{ };
	};
	[[nodiscard]] std::optional<projectile_frame> read_projectile( const entity_view&, const entity_record&,
																   std::uintptr_t client, const math::vector3& camera );
	struct inferno_patch {
		math::vector3 position{ };
		float radius{ }, target_radius{ };
		std::array<float, 15> traces{ };
		bool burning{ };
	};
	struct inferno_frame {
		std::uint32_t handle{ };
		int count{ };
		float lifetime{ };
		std::array<inferno_patch, 64> patches{ };
	};
	[[nodiscard]] std::optional<inferno_frame> read_inferno( const entity_view&, const entity_record&,
															 std::uintptr_t client );
	struct rules_layout {
		std::uintptr_t proxy_vtable{}, rules_vtable{};
		std::uint32_t pointer{}, phase{}, intro{}, freeze{}, round_start{};
	};
	struct rules_frame {
		int phase{ };
		bool intro{ }, freeze{ };
		float round_start{ };
		[[nodiscard]] bool cinematic( ) const
		{
			return intro || phase >= 4;
		}
		[[nodiscard]] bool freezetime( std::optional<float> now ) const
		{
			return freeze || ( now && round_start > *now );
		}
	};
	struct bomb_frame {
		std::uint32_t handle{ };
		int site{ };
		float remaining{ }, timer_length{ };
		bool exploding{ }, defusing{ };
		std::optional<int> damage;
		int health{ };
	};
	[[nodiscard]] std::optional<float> read_current_time( std::uintptr_t storage );
	[[nodiscard]] std::optional<float> read_current_time( std::uintptr_t storage, std::uint32_t offset );
	[[nodiscard]] std::optional<rules_frame> read_game_rules( const entity_view&, const entity_record&, const rules_layout& );
	[[nodiscard]] std::optional<bomb_frame> read_bomb( const entity_view&, const entity_record&, std::uintptr_t client,
													   float current_time );

	[[nodiscard]] std::optional<rules_frame> read_game_rules( const entity_view&, const entity_record& proxy,
															  std::uintptr_t client );

	[[nodiscard]] std::optional<local_player> read_local_player( const entity_view& entities,
																 const player_layout& layout );
	[[nodiscard]] std::size_t reveal_enemy_radar( const entity_view& entities, const player_layout& layout,
												  const local_player& local );

	void poll_local_player( bool reveal_radar = false );
	[[nodiscard]] std::uintptr_t client_base( );
	[[nodiscard]] std::optional<entity_view> current_entities( );
	[[nodiscard]] std::optional<entity_view> runtime_entities( );
	[[nodiscard]] std::optional<local_player> latest_local_player( );
} // namespace velocity::game
