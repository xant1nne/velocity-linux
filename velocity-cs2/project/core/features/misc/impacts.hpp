
// ================================================================================
// TG Project: @imguisource_bot
// Main: @ImGui_Source_FIXNEY - ImGui Source
// Additional: @il2cpp_src - shit src 🧨
// ================================================================================

#pragma once
#include <core/systems/events.hpp>
#include <utilities/math/math.hpp>
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>
#include <string>
#include <string_view>
#include <filesystem>
#include <span>
#include <optional>
#include <core/features/misc/kill_lightning.hpp>
#include <utilities/animation.hpp>
namespace xdraw {
	class draw_list;
}
namespace features::misc {
	struct hit_data {
		enum class weapon_type {
			gun,
			knife,
			taser
		};
		std::array<char, 65> name{ };
		int damage{ }, health{ }, hitgroup{ }, expected_hitgroup{ -1 };
		const char* expected_reason{ "unknown" };
		double time{ };
		weapon_type weapon{ };
		[[nodiscard]] const char* hitgroup_name( ) const;
		[[nodiscard]] std::string message( ) const;
		[[nodiscard]] std::string chat_message( ) const;
	};
	struct hitmarker {
		math::vector3 position{ };
		float time{ };
		int damage{ };
		std::uint32_t local_pawn{ };
		bool show_marker{ true }, show_effect{ }, hit_sound{ }, death_sound{ }, precise{ };
		bool show_log{ }, console_log{ };
		hit_data data;
		std::uint32_t victim_pawn{ };
		bool death_effect{ };
		std::optional<math::vector3> strike_target;
	};
	struct bullet_impact {
		math::vector3 position{ }, eye{ };
		float time{ };
		std::uint32_t local_pawn{ };
		unsigned order{ };
	};
	struct bullet_tracer {
		math::vector3 start{ }, end{ };
		float time{ }, duration{ }, width{ 2.0f };
		int style{ 2 };
		std::uint32_t seed{ };
		std::uint8_t r{ 255 }, g{ 255 }, b{ 255 }, a{ 255 };
		std::uint32_t local_pawn{ };
	};
	struct bullet_spark_burst {
		math::vector3 position{ };
		float time{ }, duration{ 0.55f }, size{ 1.5f };
		int style{ 0 }, count{ 12 };
		std::uint32_t seed{ };
		std::uint8_t r{ 255 }, g{ 255 }, b{ 255 }, a{ 255 };
		std::uint32_t local_pawn{ };
	};
	class impacts {
	public:
		[[nodiscard]] bool initialize( );
		void update( bool marker, bool effect, bool team_mode, bool hit_sound = false, bool death_sound = false,
					 bool hit_log = false, bool console_log = false, bool chat_log = false, bool bullet_overlay = false,
					 bool bullet_sparks = false, bool bullet_tracers = false, bool death_effect = false );
		void on_player_hurt( void* event, std::uintptr_t client );
		void on_bullet_impact( void* event, std::uintptr_t client );
		void on_report_hit( std::uintptr_t message, std::uintptr_t client );
		[[nodiscard]] static unsigned chat_test_messages( );
		[[nodiscard]] static bool match_position( hitmarker& marker, std::span<hitmarker> reports );
		[[nodiscard]] bool push( const hitmarker& marker );
		[[nodiscard]] bool pop( hitmarker& marker );
		[[nodiscard]] bool push( const bullet_impact& impact );
		[[nodiscard]] bool pop( bullet_impact& impact );
		[[nodiscard]] static bool correct_impacts( std::span<bullet_impact> impacts );
		void render_bullet_impact_overlays( xdraw::draw_list& list, float time, std::uint32_t pawn );
		void on_render( xdraw::draw_list& list );
		void add_hit_log( const hit_data& data );
		void on_render_notifications( xdraw::draw_list& list );
		void reset_render_resources( );
		[[nodiscard]] float weapon_lightning_strength( std::uint32_t pawn );
		[[nodiscard]] static hit_data make_hit_data( std::string_view name, int damage, int health, int hitgroup,
													 std::string_view weapon );
		[[nodiscard]] bool active( bool world_only = false ) const;
		[[nodiscard]] static std::filesystem::path custom_sounds_directory( );
		[[nodiscard]] static std::vector<std::string> list_custom_sounds( );
		[[nodiscard]] static bool valid_sound_filename( std::string_view name );
		[[nodiscard]] static bool prepare_custom_sound( std::string_view name );
		static void prepare_sound( int type, std::string_view custom_file );
		[[nodiscard]] static bool play_sound( int type, float volume, std::string_view custom_file );
		static void refresh_custom_sounds( );

	private:
		struct log_span {
			std::string text;
			bool accent{ };
			float width{ };
		};
		struct log {
			std::vector<log_span> spans;
			animation::spring offset;
			animation::fade alpha;
			double time{ };
			float duration{ }, width{ }, height{ };
			bool snapped{ }, fading_out{ }, is_miss{ };
		};
		std::vector<log> m_logs;
		struct pending_hit {
			std::atomic<unsigned> state{ };
			hitmarker marker;
		};
		std::array<pending_hit, 32> m_pending;
		struct pending_bullet {
			std::atomic<unsigned> state{ };
			bullet_impact impact;
		};
		std::array<pending_bullet, 128> m_pending_bullets;
		std::atomic<unsigned> m_bullet_write{ };
		std::vector<bullet_impact> m_bullet_impacts, m_buffered_impacts;
		std::vector<bullet_tracer> m_bullet_tracers;
		std::vector<kill_lightning::strike> m_strikes;
		std::vector<bullet_spark_burst> m_bullet_sparks;
		std::atomic<unsigned> m_write{ }, m_options{ };
		std::atomic<std::uint32_t> m_local_pawn{ };
		systems::event_key m_attacker, m_userid, m_damage, m_health, m_hitgroup, m_weapon;
		std::array<systems::event_key, 3> m_coordinates;
		bool m_ready{ };
		std::vector<hitmarker> m_hitmarkers, m_reports;
		kill_lightning::clock::time_point m_weapon_hit{ };
		std::uint32_t m_weapon_owner{ };
		float m_hit_effect_time{ };
		std::uint32_t m_effect_pawn{ };
		void render_hit_effect( xdraw::draw_list& list, float time );
	};
	inline impacts g_impacts;
} // namespace features::misc
