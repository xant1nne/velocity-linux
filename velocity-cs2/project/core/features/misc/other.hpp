
// ================================================================================
// Protected source: @imguisource_bot
// Official channels: t.me/ImGui_Source_FIXNEY & t.me/il2cpp_src
// ================================================================================

#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <string>
namespace features::misc {
	struct autobuy_options {
		bool enabled{ };
		int primary_weapon{ }, secondary_weapon{ };
		bool armor{ }, taser{ }, defuser{ };
		std::array<bool, 5> grenades{ };
	};
	[[nodiscard]] std::string autobuy_command( const autobuy_options& options );
	struct name_changer_options {
		bool clantag{ }, override_name{ };
		std::string name;
		std::string clantag_text{ "velocity" };
		int clantag_anim{ 1 };
		float clantag_speed{ 1.0f };
		bool clantag_brackets{ true };
	};
	class name_changer {
	public:
		[[nodiscard]] std::string update( const name_changer_options& options, std::uint32_t controller,
										  std::string_view current_name, std::uint64_t milliseconds );

	private:
		std::string m_original_name, m_last_sent_name;
		std::uint32_t m_controller{ };
		bool m_active{ }, m_restoring{ };
	};
	using death_notice_fn = void ( * )( std::uintptr_t, std::uintptr_t );
	void create_death_notice( std::uintptr_t hud, std::uintptr_t event, bool own_kill, death_notice_fn original );
	class other {
	public:
		static void update_autobuy( const autobuy_options& options, bool ready );
		static void on_round_start( );
		static void on_round_end( );
		static void update_killfeed( bool preserve, bool auto_clear );
		static void poll_killfeed( );
		static void clear_killfeed( );
		static void update_name_changer( const name_changer_options& options );
		static void poll_native_clantag( );
		static void on_frame_stage_notify( );
	};
} // namespace features::misc
