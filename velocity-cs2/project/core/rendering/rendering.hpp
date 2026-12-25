
// ================================================================================
// Оригинал опубликован в @imguisource_bot
// TG: ImGui Source - @ImGui_Source_FIXNEY
// TG: shit src 🧨 - @il2cpp_src
// ================================================================================

#pragma once
#include <external/xdraw/xui/xui.hpp>
namespace rendering {
	class menu {
	public:
		void initialize_graphics( );

		void draw( );
		void shutdown( ) const;

		void toggle( )
		{
			this->m_open = !this->m_open;
		}
		[[nodiscard]] bool is_open( ) const
		{
			return this->m_open;
		}
		void apply_saved_cursor( );

		enum class tab : int {
			ragebot,
			legitbot,
			player,
			world,
			skins,
			misc,
			config,
			count
		};

	public:
		bool draw_intro( );
		void draw_side_bar( float h );
		void draw_top_bar( float w );
		void draw_theme_swatches( float sb_x, float avatar_y );
		void try_load_user_avatar( );
		void apply_theme_preset( int preset );
		void sync_theme_style( ) const;
		void draw_search_results( float x, float y, float w, float h );
		void rebuild_search_index( );
		void close_search( );
		void activate_search_result( std::size_t index );

		void draw_ragebot( float group_w ) const;
		void draw_legitbot( float group_w ) const;
		void draw_player( float group_w ) const;
		void draw_world( float group_w ) const;
		void draw_skins( float group_w ) const;
		void draw_misc( float group_w ) const;
		void draw_config( float group_w );

		bool m_open{ true };
		bool m_config_modal_open{ };
		bool m_config_cloud_refresh_pending{ };
		bool m_config_advanced_open{ };
		bool m_last_open{ true };
		float m_open_anim{ 1.0f };
		std::uint8_t m_saved_relative_mouse{ };
		bool m_has_saved_cursor{ };
		int m_saved_cursor_x{ };
		int m_saved_cursor_y{ };

		float m_x{ 100.0f };
		float m_y{ 100.0f };
		float m_anim_y{ 100.0f };
		float m_w{ 860.0f };
		float m_h{ 640.0f };
		float m_body_x{ };
		float m_body_y{ };
		float m_body_w{ };
		float m_body_h{ };

		int m_tab{ };
		int m_subtab{ };
		std::array<int, 7> m_saved_subtabs{ };
		int m_subtab_pill_tab{ -1 };
		float m_subtab_pill_x{ -1.0f };
		float m_intro_elapsed{ };
		float m_intro_assets_ready_at{ -1.0f };
		float m_intro_bar_phase{ };
		bool m_intro_base_graphics_ready{ };
		bool m_intro_finished{ };
		bool m_search_open{ };
		int m_theme_preset{ -1 };
		float m_user_avatar_retry_delay{ };
		std::string m_search_query{ };
		std::vector<std::size_t> m_search_visible_indices{ };

		struct search_entry {
			std::string name{ };
			std::string category{ };
			std::string name_lower{ };
			std::string category_lower{ };
			int tab{ };
			int subtab{ };
			int bind_key{ };
		};
		std::vector<search_entry> m_search_entries{ };

		struct textures {
			struct entry {
				std::shared_ptr<xdraw::texture> resource{ };
				int width{ };
				int height{ };
			};

			entry logo{ };
			entry user{ };
			entry tabs[ 7 ]{ };
			entry search{ };
			entry settings{ };
			entry cfg_folder_on{ };
			entry cfg_folder_off{ };
			entry cfg_cloud_on{ };
			entry cfg_cloud_off{ };
			entry cfg_plus{ };
			entry intro_splash{ };
		} m_textures{ };

		static constexpr auto k_max_subtabs{ 6 };

		struct subtab_info {
			const char* names[ k_max_subtabs ]{ };
			int count{ };
		};

		static constexpr subtab_info k_subtab_defs[ static_cast<int>( tab::count ) ]{
			{ { "pistol", "smg", "rifle", "shotgun", "sniper", "lmg" }, 6 },
			{ { "pistol", "smg", "rifle", "shotgun", "sniper", "lmg" }, 6 },
			{ { "enemies", "allies", "local" }, 3 },
			{ { "esp", "ambience" }, 2 },
			{ { "guns", "knives", "gloves", "agents" }, 4 },
			{ { "main", "combat & fx", "view & removals", "hud" }, 4 },
			{ { "general" }, 1 }
		};
	};

	class fonts {
	public:
		enum class size : std::uint8_t {
			petite,
			normal,
			big,
			count
		};

		struct family_t {
			std::array<xdraw::font*, static_cast<std::size_t>( size::count )> sizes{ };

			xdraw::font* operator[]( size size ) const
			{
				return this->sizes[ static_cast<std::size_t>( size ) ];
			}
			xdraw::font*& operator[]( size size )
			{
				return this->sizes[ static_cast<std::size_t>( size ) ];
			}
		};

		void initialize( );

		family_t inter_medium{ };
		family_t inter_bold{ };
		family_t smallest_pixel7{ };

	private:
		void load_family( family_t& family, std::span<const std::byte> data, const std::array<float, static_cast<std::size_t>( size::count )>& sizes );
	};

	inline fonts g_fonts;
} // namespace rendering
