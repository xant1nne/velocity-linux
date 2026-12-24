
// ================================================================================
// Телеграм экосистема:
// - Бот: t.me/imguisource_bot
// - Канал 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// - Канал 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/rendering/context.hpp>
#include <atomic>
#include <core/rendering/rendering.hpp>
#include <core/settings.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/features/changer/econ_item_system.hpp>
#include <utilities/custom_agents.hpp>
#include <core/systems/model_preview.hpp>
#include <core/systems/equipment_icons.hpp>
#include <core/features/esp/other/other.overlay.hpp>
#include <core/features/esp/projectile/inferno.overlay.hpp>

namespace velocity {

	namespace {

		rendering::menu original;
		std::atomic<bool> menu_visible{ true };
		bool graphics_ready = false;

		const bool initialized = []( ) {


			original.m_saved_subtabs[ original.m_tab ] = original.m_subtab;
			settings::finalize_binds( );
			config::initialize( );

			return true;
		}( );

	}

	void ensure_menu_graphics( )
	{
		if ( !graphics_ready )
		{
			( void )features::changer::g_econ_item_system.initialize( );
			rendering::g_fonts.initialize( );
			original.initialize_graphics( );
			graphics_ready = true;
		}
	}

	void draw_menu( )
	{
		ensure_menu_graphics( );

		features::changer::g_econ_item_system.begin_image_frame( );
		native_preview::g_preview.begin_frame( );
		original.draw( );
	}

	void shutdown_menu( )
	{
		features::misc::impacts::refresh_custom_sounds( );
		custom_agents::wait( );
		native_preview::g_preview.clear( );
		game::equipment_icons.clear( );
		game::clear_other_visuals( );
		game::clear_infernos( );
		features::changer::g_econ_item_system.flush_skin_images( );

		original.m_textures = { };
		original.m_intro_base_graphics_ready = false;
		rendering::g_fonts = { };
		graphics_ready = false;
	}

	void set_menu_open( bool open )
	{
		original.m_open = open;
		menu_visible.store( open, std::memory_order_release );
		if ( !open )
		{
			xui::ctx( ).active_text_input = xui::null_id;
		}
	}

	void initialize_menu_visibility( bool open )
	{
		original.m_open = open;
		menu_visible.store( open, std::memory_order_release );
		original.m_open_anim = open ? 1.f : 0.f;
	}

	bool select_menu_page( std::string_view name, int subtab )
	{
		const char* names[] = { "ragebot", "legitbot", "player", "world", "skins", "misc", "config" };
		for ( int tab = 0; tab < 7; tab++ )
		{
			if ( name == names[ tab ] )
			{
				if ( subtab < 0 || subtab >= original.k_subtab_defs[ tab ].count )
				{
					return false;
				}

				original.close_search( );
				original.m_tab = tab;
				original.m_subtab = subtab;
				original.m_saved_subtabs[ tab ] = subtab;
				return true;
			}
		}

		return false;
	}

	bool menu_open( )
	{
		return menu_visible.load( std::memory_order_acquire );
	}

	bool menu_draw_active( )
	{
		return original.m_open || original.m_open_anim >= .01f;
	}

}
