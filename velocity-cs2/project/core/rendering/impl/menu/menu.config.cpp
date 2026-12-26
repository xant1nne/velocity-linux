#include <pch/platform.hpp>
#include <core/settings.hpp>
#include <utilities/utf8_text.hpp>
#include <core/rendering/rendering.hpp>
#include <core/systems/lua/lua_engine.hpp>
#include <ctime>
#include <memory>

namespace rendering {

	namespace detail {

		std::string search_buf{ };
		std::string new_config_name{ };
		std::vector<std::wstring> config_list{ };
		auto selected{ -1 };
		auto needs_refresh{ true };

		auto confirm_delete{ false };
		auto confirm_reset{ false };
		auto confirm_timer{ 0.0f };

		static inline bool copy_to_clipboard( const std::string& text )
		{
			return SDL_SetClipboardText( text.c_str( ) );
		}

		static inline std::string paste_from_clipboard( )
		{
			const std::unique_ptr<char, decltype( &SDL_free )> value( SDL_GetClipboardText( ), SDL_free );
			return value ? value.get( ) : "";
		}

		static inline std::wstring_view selected_name( )
		{
			if ( detail::selected < 0 || detail::selected >= static_cast<int>( detail::config_list.size( ) ) )
			{
				return { };
			}

			return detail::config_list[ detail::selected ];
		}

		static void refresh_profiles( std::wstring preferred_name )
		{
			config_list = config::registry::list( );
			const auto match = std::ranges::find( config_list, preferred_name );
			selected = match == config_list.end( ) ? -1 : static_cast<int>( match - config_list.begin( ) );
			needs_refresh = false;
		}

		static inline void reset_defaults( )
		{
			auto& reg = config::detail::get_registry( );

			for ( auto& f : reg.fields )
			{
				char key_str[ 12 ];
				std::snprintf( key_str, sizeof( key_str ), "%08x", f.key );

				auto def = reg.defaults.find( key_str );
				if ( def != reg.defaults.end( ) )
				{
					config::serial::json_to_field( *def, f );
				}
			}

			settings::finalize_binds( );
		}

	} // namespace detail

	void menu::draw_config( float group_w )
	{
		( void )group_w;

		if ( detail::needs_refresh )
		{
			detail::refresh_profiles( std::wstring( detail::selected_name( ) ) );
		}

		const auto dt = xdraw::delta_time( );

		if ( detail::confirm_delete || detail::confirm_reset )
		{
			detail::confirm_timer += dt;

			if ( detail::confirm_timer > 3.0f )
			{
				detail::confirm_delete = false;
				detail::confirm_reset = false;
			}
		}

		auto& dl = xui::draw::current( );
		const auto& s = xui::ctx( ).style;
		const auto& input = xui::ctx( ).input;
		const auto half_w = ( this->m_body_w - tokens::gap ) * 0.5f;

		// Left half: Menu theme, opacity, accent & visual settings
		xui::layout::set_cursor( this->m_body_x - this->m_x, this->m_body_y - this->m_y );
		if ( xui::begin_child( "##cfg_menu_panel", half_w, this->m_body_h, true ) )
		{
			auto& misc = settings::g_misc;
			constexpr const char* theme_names[]{ "Default", "Soft Terminal", "Cold Steel", "Ember Dark", "Neon", "Skeet" };
			const int prev_theme = misc.menu_theme.value;
			const float prev_opacity = misc.menu_opacity.value;
			const auto prev_accent = misc.menu_accent.value;

			if ( xui::combo( "theme##menu", misc.menu_theme.value, theme_names, 6 ) &&
				 misc.menu_theme.value != prev_theme )
			{
				this->apply_theme_preset( misc.menu_theme.value );
			}

			float opacity_pct = std::clamp( misc.menu_opacity.value, 0.45f, 1.0f ) * 100.0f;
			if ( xui::slider_float( "menu opacity##menu", opacity_pct, 45.0f, 100.0f, "%.0f%%" ) )
			{
				misc.menu_opacity.value = std::clamp( opacity_pct / 100.0f, 0.45f, 1.0f );
			}

			xui::color_picker( "accent color##menu", misc.menu_accent );
			if ( std::uint32_t( misc.menu_accent.value ) != std::uint32_t( prev_accent ) )
			{
				misc.menu_accent_custom.value = true;
			}

			if ( xui::button( "reset to theme default", xui::layout::avail( ).first, 24.0f ) )
			{
				misc.menu_accent_custom.value = false;
				this->apply_theme_preset( misc.menu_theme.value );
			}

			if ( misc.menu_opacity.value != prev_opacity ||
				 std::uint32_t( misc.menu_accent.value ) != std::uint32_t( prev_accent ) )
			{
				this->apply_theme_preset( misc.menu_theme.value );
			}

			xui::layout::separator( );
			xui::checkbox( "menu backdrop blur", misc.menu_backdrop_blur );
			xui::checkbox( "menu snow", misc.menu_snow );

			xui::end_child( );
		}

		// Right half: Config profiles
		xui::layout::set_cursor( this->m_body_x - this->m_x + half_w + tokens::gap, this->m_body_y - this->m_y );

		if ( !xui::begin_child( "##cfg_panel", half_w, this->m_body_h, false ) )
		{
			return;
		}

		xui::text_input( "##cfg_search", detail::search_buf, 64, "search configs..." );

		constexpr auto btn_h{ 28.0f };
		const auto [ avail_w, avail_h ] = xui::layout::avail( );
		const auto list_h = std::max( 80.0f, avail_h - ( btn_h * 2.0f + s.item_spacing_y * 2.0f ) );

		if ( xui::begin_child( "##cfg_list", avail_w, list_h, true ) )
		{
			const auto row_w = xui::layout::avail( ).first;
			constexpr auto row_h{ 28.0f };
			auto visible_rows{ 0 };
			const auto search = utf8_text::lower( detail::search_buf );

			for ( auto i = 0; i < static_cast<int>( detail::config_list.size( ) ); ++i )
			{
				const auto name = utf8_text::from_wide( detail::config_list[ i ] );

				if ( !search.empty( ) && utf8_text::lower( name ).find( search ) == std::string::npos )
				{
					continue;
				}

				const auto row = xui::layout::item( row_w, row_h );
				const auto is_selected = ( detail::selected == i );
				const auto is_hovered = input.in_rect( row );

				if ( is_hovered && input.mouse_clicked && !xui::ctx( ).overlay_blocking( ) )
				{
					detail::selected = i;
					detail::confirm_delete = false;
					detail::confirm_reset = false;
				}

				const auto hover_anim = xui::anim::lerp( xui::fnv1a( "cfgrow" ) + i, is_hovered ? 1.0f : 0.0f, 14.0f );
				const auto sel_anim = xui::anim::lerp( xui::fnv1a( "cfgsel" ) + i, is_selected ? 1.0f : 0.0f, 10.0f );

				if ( s.tui_mode )
				{
					if ( sel_anim > 0.01f )
					{
						dl.rect_filled( row.x, row.y, row.w, row.h,
										tokens::col_accent.alpha( static_cast<std::uint8_t>( 235.0f * sel_anim ) ),
										xdraw::corner_radius{ 0.0f } );
					}
					else if ( hover_anim > 0.01f )
					{
						dl.rect_filled( row.x, row.y, row.w, row.h,
										tokens::col_accent.alpha( static_cast<std::uint8_t>( 32.0f * hover_anim ) ),
										xdraw::corner_radius{ 0.0f } );
					}
					const auto [ tw, th ] = xdraw::measure_text( name );
					const auto text_col = is_selected ? xui::lerp( tokens::col_text, s.checkbox_mark_icon, sel_anim )
													  : xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim );
					const float ty = row.y + ( row.h - th ) * 0.5f;
					if ( is_hovered || is_selected )
					{
						dl.text( row.x + 5.0f, ty, ">", is_selected ? text_col : tokens::col_accent );
					}
					dl.text( row.x + 15.0f, ty, name, text_col );
				}
				else
				{
					if ( sel_anim > 0.01f )
					{
						const auto col = s.theme_mode == 5
											 ? xdraw::color{ 20, 20, 20, static_cast<std::uint8_t>( 220.0f * sel_anim ) }
											 : tokens::col_accent.alpha( static_cast<std::uint8_t>( 70.0f * sel_anim ) );
						if ( s.chamfer > 0.0f )
							xui::draw::chamfer_box( dl, row.x, row.y, row.w, row.h, 3.5f, col, tokens::col_accent.alpha( static_cast<std::uint8_t>( 110.0f * sel_anim ) ), 1.0f );
						else
							dl.rect_filled( row.x, row.y, row.w, row.h, col, xdraw::corner_radius{ s.theme_mode == 5 ? 0.0f : 6.0f } );
					}
					else if ( hover_anim > 0.01f )
					{
						const auto col = s.theme_mode == 5
											 ? xdraw::color{ 32, 32, 32, static_cast<std::uint8_t>( 190.0f * hover_anim ) }
											 : tokens::col_elevated.alpha( static_cast<std::uint8_t>( 255.0f * hover_anim * 0.5f ) );
						if ( s.chamfer > 0.0f )
							xui::draw::chamfer_box( dl, row.x, row.y, row.w, row.h, 3.5f, col );
						else
							dl.rect_filled( row.x, row.y, row.w, row.h, col, xdraw::corner_radius{ s.theme_mode == 5 ? 0.0f : 6.0f } );
					}

					const auto [ tw, th ] = xdraw::measure_text( name );
					const auto text_col = is_selected ? xui::lerp( tokens::col_text, tokens::col_accent, sel_anim )
													  : xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim );

					dl.text( row.x + 10.0f, row.y + ( row.h - th ) * 0.5f, name, text_col );
				}

				visible_rows++;
			}

			if ( visible_rows == 0 )
			{
				const auto row = xui::layout::item( row_w, row_h );
				dl.text( row.x + 10.0f, row.y + 6.0f, detail::config_list.empty( ) ? "no configs found" : "no matches",
						 tokens::col_text_dim );
			}

			xui::end_child( );
		}

		const auto btn_w = ( avail_w - s.item_spacing_x * 3.0f ) / 4.0f;
		const auto profile_name = detail::selected_name( );

		if ( xui::button( "save", btn_w, btn_h ) && !profile_name.empty( ) && config::registry::save( profile_name ) )
		{
			detail::needs_refresh = true;
		}

		xui::layout::same_line( );

		if ( xui::button( "load", btn_w, btn_h ) && !profile_name.empty( ) && config::registry::load( profile_name ) )
		{
			settings::finalize_binds( );
			this->apply_theme_preset( settings::g_misc.menu_theme.value );
		}

		xui::layout::same_line( );

		if ( detail::confirm_reset )
		{
			if ( xui::button( "confirm", btn_w, btn_h ) )
			{
				detail::reset_defaults( );
				detail::confirm_reset = false;
			}
		}
		else if ( xui::button( "reset", btn_w, btn_h ) )
		{
			detail::confirm_reset = true;
			detail::confirm_delete = false;
			detail::confirm_timer = 0.0f;
		}

		xui::layout::same_line( );

		xui::button( "create", btn_w, btn_h );
		if ( xui::begin_popup( "##cfg_create", 240.0f, true ) )
		{
			const auto popup_id = xui::ctx( ).inside_overlay;
			xui::text_input( "##cfg_new_name", detail::new_config_name, 64, "config name..." );
			const auto popup_btn_w = ( xui::layout::avail( ).first - s.item_spacing_x ) / 2.0f;
			if ( xui::button( "confirm", popup_btn_w, btn_h ) )
			{
				const auto first = detail::new_config_name.find_first_not_of( " \t\r\n" );
				const auto last = detail::new_config_name.find_last_not_of( " \t\r\n" );
				const auto name = first == std::string::npos ? std::string{ }
									  : detail::new_config_name.substr( first, last - first + 1 );
				const auto wname = utf8_text::to_wide( name );
				const auto configs = config::registry::list( );
				const auto normalized_name = utf8_text::lower( utf8_text::from_wide( wname ) );
				const auto duplicate = std::any_of( configs.begin( ), configs.end( ), [ & ]( const auto& existing ) {
					return utf8_text::lower( utf8_text::from_wide( existing ) ) == normalized_name;
				} );
				if ( !wname.empty( ) && !duplicate && config::registry::save( wname ) )
				{
					detail::refresh_profiles( wname );
					detail::search_buf.clear( );
					detail::new_config_name.clear( );
					xui::overlays::close( popup_id );
				}
			}
			xui::layout::same_line( );
			if ( xui::button( "cancel", popup_btn_w, btn_h ) )
			{
				detail::new_config_name.clear( );
				xui::overlays::close( popup_id );
			}
			xui::end_popup( );
		}

		xui::layout::new_line( );
		const auto btn_w2 = ( avail_w - s.item_spacing_x * 2.0f ) / 3.0f;
		const auto selected_name = detail::selected_name( );
		if ( detail::confirm_delete )
		{
			if ( xui::button( "confirm", btn_w2, btn_h ) && !selected_name.empty( ) )
			{
				if ( config::registry::remove( selected_name ) )
				{
					detail::selected = -1;
				}

				detail::needs_refresh = true;
				detail::confirm_delete = false;
			}
		}
		else if ( xui::button( "delete", btn_w2, btn_h ) && !selected_name.empty( ) )
		{
			detail::confirm_delete = true;
			detail::confirm_reset = false;
			detail::confirm_timer = 0.0f;
		}

		xui::layout::same_line( );

		if ( xui::button( "import", btn_w2, btn_h ) )
		{
			const auto clip = detail::paste_from_clipboard( );
			if ( !clip.empty( ) )
			{
				const auto result = config::import_auto( clip );
				if ( result.success )
				{
					settings::finalize_binds( );

					std::wstring wname{ };

					if ( !result.name.empty( ) )
					{
						wname = utf8_text::to_wide( result.name );
					}
					else
					{
						std::time_t now = std::time( nullptr );
						std::tm st{ };
						localtime_r( &now, &st );
						wchar_t buf[ 128 ]{ };
						std::swprintf( buf, 128, L"import_%04d%02d%02d_%02d%02d%02d", ( st.tm_year + 1900 ),
									   ( st.tm_mon + 1 ), st.tm_mday, st.tm_hour, st.tm_min, st.tm_sec );
						wname = buf;
					}

					if ( config::registry::save( wname ) )
					{
						detail::needs_refresh = true;
					}
				}
			}
		}

		xui::layout::same_line( );

		if ( xui::button( "export", btn_w2, btn_h ) )
		{
			const auto name = utf8_text::from_wide( detail::selected_name( ) );
			const auto code = config::export_share_words( name );
			if ( !code.empty( ) )
			{
				detail::copy_to_clipboard( code );
			}
		}

		xui::end_child( );
	}

	void menu::draw_extensions( float group_w )
	{
		( void )group_w;
		if ( this->m_subtab == 1 )
		{
			velocity::lua::g_engine.draw_menu_console( this->m_body_x, this->m_body_y, this->m_body_w, this->m_body_h,
													   this->m_x, this->m_y );
			return;
		}
		velocity::lua::g_engine.draw_menu_scripts( this->m_body_x, this->m_body_y, this->m_body_w, this->m_body_h,
												   this->m_x, this->m_y );
	}

} // namespace rendering
