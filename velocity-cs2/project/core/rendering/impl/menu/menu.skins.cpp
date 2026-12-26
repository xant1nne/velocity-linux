#include <pch/platform.hpp>
#include <core/settings.hpp>
#include <core/rendering/rendering.hpp>
#include <core/features/changer/panorama_preview.hpp>
#include <core/features/misc/scoreboard_weapons.hpp>
#include <core/features/changer/econ_item_system.hpp>
#include <core/features/changer/custom_agent.hpp>
#include <utilities/custom_agents.hpp>
#include <core/systems/model_preview.hpp>
namespace rendering {

	namespace detail {

		inline static void draw_skin_card_frame( xdraw::draw_list& dl, const xui::rect& card, xdraw::color bg,
												 xdraw::color border = xdraw::color{ 0, 0, 0, 0 }, float border_thick = 1.0f )
		{
			const auto& s = xui::ctx( ).style;
			if ( s.chamfer > 0.0f )
			{
				const float cut = std::clamp( s.chamfer * 0.55f, 3.5f, std::min( card.w, card.h ) * 0.25f );
				const auto eff_border = border.a > 0 ? border : s.child_border.alpha( static_cast<std::uint8_t>( s.child_border.a * ( bg.a / 255.0f ) ) );
				xui::draw::chamfer_box( dl, card.x, card.y, card.w, card.h, cut, bg, eff_border, border_thick );
			}
			else if ( s.tui_mode || s.theme_mode == 5 )
			{
				dl.rect_filled( card.x, card.y, card.w, card.h, bg, xdraw::corner_radius{ 0.0f } );
				const auto eff_border = border.a > 0 ? border : ( s.theme_mode == 5 ? xdraw::color{ 10, 10, 10, bg.a } : s.child_border );
				dl.rect( card.x, card.y, card.w, card.h, eff_border, xdraw::corner_radius{ 0.0f }, border_thick );
				if ( s.theme_mode == 5 && card.w > 4.0f && card.h > 4.0f )
				{
					dl.rect( card.x + 1.0f, card.y + 1.0f, card.w - 2.0f, card.h - 2.0f,
							 border.a > 0 ? border : xdraw::color{ 48, 48, 48, bg.a }, xdraw::corner_radius{ 0.0f }, 1.0f );
				}
			}
			else
			{
				const float r = std::min( s.rounding * 0.8f, 8.0f );
				dl.rect_filled( card.x, card.y, card.w, card.h, bg, xdraw::corner_radius{ r } );
				if ( border.a > 0 )
				{
					dl.rect( card.x, card.y, card.w, card.h, border, xdraw::corner_radius{ r }, border_thick );
				}
				else
				{
					dl.rect( card.x, card.y, card.w, card.h, s.child_border.alpha( static_cast<std::uint8_t>( s.child_border.a * ( bg.a / 255.0f ) ) ),
							 xdraw::corner_radius{ r }, 1.0f );
				}
			}
		}

		inline static auto& skin_map( )
		{
			return settings::g_changer.skins.data;
		}

		enum class skins_page : int {
			grid,
			browser
		};

		struct skins_state {
			skins_page current{ skins_page::grid };
			skins_page target{ skins_page::grid };
			float fade{ 1.0f };

			std::int16_t browsing_def{ };
			int browsing_agent_team{ };
			std::string search_buf{ };
			std::uint64_t preview_session{ };
			int hovered_kit_id{ -1 };
			bool preview_dragging{ };
			bool preview_3d_mode{ true };
			float preview_drag_start_x{ };
			float preview_drag_start_y{ };
			float preview_pan_x{ };
			float preview_pan_y{ };
			float preview_drag_base_y{ };
			float preview_zoom{ 1.0f };
		};

		skins_state skins_ui{ };

		constexpr xdraw::color k_rarity_colors[ 8 ]{
			xdraw::color{ 235, 235, 235, 255 }, xdraw::color{ 138, 173, 233, 255 }, xdraw::color{ 77, 116, 196, 255 },
			xdraw::color{ 138, 86, 207, 255 },	xdraw::color{ 211, 44, 230, 255 },	xdraw::color{ 235, 75, 75, 255 },
			xdraw::color{ 228, 174, 57, 255 },	xdraw::color{ 255, 215, 0, 255 }
		};

		constexpr auto k_card_w_ref{ 118.0f };
		constexpr auto k_card_h_ref{ 100.0f };
		constexpr auto k_card_gap{ 8.0f };
		constexpr auto k_columns{ 5 };
		constexpr auto k_image_h_ratio{ 0.70f };
		constexpr auto k_rarity_bar_h{ 2.0f };

		static inline const char* wear_tier( float w )
		{
			if ( w <= 0.07f )
			{
				return "FN";
			}

			if ( w <= 0.15f )
			{
				return "MW";
			}

			if ( w <= 0.38f )
			{
				return "FT";
			}

			if ( w <= 0.45f )
			{
				return "WW";
			}

			return "BS";
		}

		static inline std::string format_wear( float w )
		{
			char buf[ 32 ]{ };
			std::snprintf( buf, sizeof( buf ), "%.4f %s", w, wear_tier( w ) );
			return std::string{ buf };
		}

		static inline void request_page( skins_page p, std::int16_t def = 0 )
		{
			if ( skins_ui.current == p && skins_ui.target == p )
			{
				return;
			}

			skins_ui.target = p;
			skins_ui.fade = 1.0f;

			if ( p == skins_page::browser )
			{
				skins_ui.browsing_def = def;
				skins_ui.hovered_kit_id = -1;
				skins_ui.preview_dragging = false;
				skins_ui.preview_pan_x = 0.0f;
				skins_ui.preview_pan_y = 0.0f;
				skins_ui.preview_zoom = 1.0f;
				++skins_ui.preview_session;
				if ( def <= 0 )
				{
					features::changer::g_panorama_preview.close( );
				}
			}
			else if ( p == skins_page::grid )
			{
				features::changer::g_panorama_preview.close( );
			}
		}

		static inline const std::vector<const features::changer::econ_item_system::item_def*>& select_weapons(
			int subtab )
		{
			auto& econ = features::changer::g_econ_item_system;

			switch ( subtab )
			{
			case 1:
				return econ.knives( );
			case 2:
				return econ.gloves( );
			case 3:
				return econ.agents( );
			default:
				return econ.guns( );
			}
		}

		class wear_sub_overlay : public xui::overlay {
		public:
			wear_sub_overlay( std::uintptr_t id, const xui::rect& anchor, std::int16_t def )
				: overlay{ id, anchor }, m_def{ def }
			{
			}

			[[nodiscard]] bool hit_test( float x, float y ) const override
			{
				return this->get_popup( ).contains( x, y );
			}

			bool process_input( const xui::input_state& input ) override
			{
				if ( this->m_closing )
				{
					return false;
				}

				const auto popup = this->get_popup( );
				if ( input.mouse_clicked && !popup.contains( input.mouse_x, input.mouse_y ) )
				{
					this->m_closing = true;
					return false;
				}

				return popup.contains( input.mouse_x, input.mouse_y );
			}

			void render( const xui::style& style, const xui::input_state& ) override
			{
				const auto dt = xdraw::delta_time( );
				const auto popup = this->get_popup( );

				const auto speed = this->m_closing ? 18.0f : 16.0f;
				const auto target = this->m_closing ? 0.0f : 1.0f;
				this->m_open_anim += ( target - this->m_open_anim ) * std::min( speed * dt, 1.0f );

				if ( this->m_open_anim < 0.01f && this->m_closing )
				{
					this->m_closed = true;
					return;
				}

				const auto et = xui::ease::out_cubic( this->m_open_anim );
				const auto alpha_mult = et;
				const auto animated_h = popup.h * et;

				auto& dl = xdraw::get( xdraw::layer::top );

				auto bg = style.popup_bg;
				bg.a = static_cast<std::uint8_t>( bg.a * alpha_mult );
				auto border = xui::lighten( style.popup_border, 1.1f );
				border.a = static_cast<std::uint8_t>( border.a * alpha_mult );

				xui::draw::themed_panel( dl, popup.x, popup.y, popup.w, animated_h, bg, border, style, 0.65f, !this->m_closing,
										 static_cast<std::uint8_t>( 210.0f * alpha_mult ) );

				if ( et < 0.2f )
				{
					return;
				}

				xui::draw::push_layer( xdraw::layer::top );
				dl.push_clip( popup.x, popup.y, popup.w, animated_h );

				xui::window_state ws{ };
				ws.title = "##wear_sub";
				ws.bounds = popup;
				ws.cursor_x = style.window_pad_x;
				ws.cursor_y = style.window_pad_y;
				ws.is_child = true;

				auto& c = xui::ctx( );
				c.windows.push_back( std::move( ws ) );
				xui::push_id( this->m_id );

				const auto prev_inside = c.inside_overlay;
				c.inside_overlay = this->m_id;

				const auto it = skin_map( ).find( this->m_def );
				if ( it != skin_map( ).end( ) )
				{
					xui::slider_float( "wear", it->second.wear, 0.0f, 1.0f, "%.4f" );
				}

				c.inside_overlay = prev_inside;

				xui::pop_id( );
				c.windows.pop_back( );
				dl.pop_clip( );
				xui::draw::pop_layer( );
			}

		private:
			[[nodiscard]] xui::rect get_popup( ) const
			{
				return { this->m_anchor.x, this->m_anchor.y, 220.0f, 56.0f };
			}

			std::int16_t m_def{ };
			float m_open_anim{ };
		};

		class seed_sub_overlay : public xui::overlay {
		public:
			seed_sub_overlay( std::uintptr_t id, const xui::rect& anchor, std::int16_t def )
				: overlay{ id, anchor }, m_def{ def }
			{
				const auto it = skin_map( ).find( def );
				if ( it != skin_map( ).end( ) )
				{
					this->m_buf = std::to_string( it->second.seed );
				}
			}

			[[nodiscard]] bool hit_test( float x, float y ) const override
			{
				return this->get_popup( ).contains( x, y );
			}

			bool process_input( const xui::input_state& input ) override
			{
				if ( this->m_closing )
				{
					return false;
				}

				const auto popup = this->get_popup( );
				if ( input.mouse_clicked && !popup.contains( input.mouse_x, input.mouse_y ) )
				{
					this->m_closing = true;
					return false;
				}

				return popup.contains( input.mouse_x, input.mouse_y );
			}

			void render( const xui::style& style, const xui::input_state& ) override
			{
				const auto dt = xdraw::delta_time( );
				const auto popup = this->get_popup( );

				const auto speed = this->m_closing ? 18.0f : 16.0f;
				const auto target = this->m_closing ? 0.0f : 1.0f;
				this->m_open_anim += ( target - this->m_open_anim ) * std::min( speed * dt, 1.0f );

				if ( this->m_open_anim < 0.01f && this->m_closing )
				{
					this->m_closed = true;
					return;
				}

				const auto et = xui::ease::out_cubic( this->m_open_anim );
				const auto alpha_mult = et;
				const auto animated_h = popup.h * et;

				auto& dl = xdraw::get( xdraw::layer::top );

				auto bg = style.popup_bg;
				bg.a = static_cast<std::uint8_t>( bg.a * alpha_mult );
				auto border = xui::lighten( style.popup_border, 1.1f );
				border.a = static_cast<std::uint8_t>( border.a * alpha_mult );

				xui::draw::themed_panel( dl, popup.x, popup.y, popup.w, animated_h, bg, border, style, 0.65f, !this->m_closing,
										 static_cast<std::uint8_t>( 210.0f * alpha_mult ) );

				if ( et < 0.2f )
				{
					return;
				}

				xui::draw::push_layer( xdraw::layer::top );
				dl.push_clip( popup.x, popup.y, popup.w, animated_h );

				xui::window_state ws{ };
				ws.title = "##seed_sub";
				ws.bounds = popup;
				ws.cursor_x = style.window_pad_x;
				ws.cursor_y = style.window_pad_y;
				ws.is_child = true;

				auto& c = xui::ctx( );
				c.windows.push_back( std::move( ws ) );
				xui::push_id( this->m_id );

				const auto prev_inside = c.inside_overlay;
				c.inside_overlay = this->m_id;

				if ( xui::text_input( "##seed_input", this->m_buf, 4, "0-1000" ) )
				{
					const auto it = skin_map( ).find( this->m_def );
					if ( it != skin_map( ).end( ) )
					{
						const auto v = std::stoi( this->m_buf );
						it->second.seed = std::clamp( v, 0, 1000 );
					}
				}

				c.inside_overlay = prev_inside;

				xui::pop_id( );
				c.windows.pop_back( );
				dl.pop_clip( );
				xui::draw::pop_layer( );
			}

		private:
			[[nodiscard]] xui::rect get_popup( ) const
			{
				return { this->m_anchor.x, this->m_anchor.y, 180.0f, 50.0f };
			}

			std::int16_t m_def{ };
			std::string m_buf{ };
			float m_open_anim{ };
		};

		class skin_context_overlay : public xui::overlay {
		public:
			skin_context_overlay( std::uintptr_t id, const xui::rect& anchor, std::int16_t def, std::string weapon_name,
								  std::string skin_name )
				: overlay{ id, anchor }, m_def{ def }, m_weapon_name{ std::move( weapon_name ) },
				  m_skin_name{ std::move( skin_name ) }
			{
				this->m_hover_anims.fill( 0.0f );
				this->m_item_anims.fill( 0.0f );
			}

			[[nodiscard]] bool hit_test( float x, float y ) const override
			{
				return this->get_popup( ).contains( x, y );
			}

			bool process_input( const xui::input_state& input ) override
			{
				if ( this->m_closing )
				{
					return false;
				}

				if ( this->m_sub_id != xui::null_id )
				{
					if ( const auto sub = xui::overlays::find( this->m_sub_id ) )
					{
						if ( sub->hit_test( input.mouse_x, input.mouse_y ) )
						{
							return false;
						}
					}
					else
					{
						this->m_sub_id = xui::null_id;
					}
				}

				const auto popup = this->get_popup( );

				if ( ( input.mouse_clicked || input.rmb_clicked ) && !popup.contains( input.mouse_x, input.mouse_y ) )
				{
					this->m_closing = true;

					if ( this->m_sub_id != xui::null_id )
					{
						xui::overlays::close( this->m_sub_id );
					}

					return true;
				}

				if ( !input.mouse_clicked || !popup.contains( input.mouse_x, input.mouse_y ) )
				{
					return popup.contains( input.mouse_x, input.mouse_y );
				}

				for ( auto i = 1; i < k_item_count; ++i )
				{
					const auto ir = this->get_item_rect( popup, i );
					if ( !ir.contains( input.mouse_x, input.mouse_y ) )
					{
						continue;
					}

					const auto it = skin_map( ).find( this->m_def );
					if ( it == skin_map( ).end( ) )
					{
						return true;
					}

					if ( i == 1 )
					{
						it->second.stattrak = !it->second.stattrak;
					}
					else if ( i == 2 || i == 3 )
					{
						if ( this->m_sub_id != xui::null_id )
						{
							xui::overlays::close( this->m_sub_id );
						}

						const auto sub_anchor = xui::rect{ popup.right( ) + 4.0f, ir.y, 0.0f, 0.0f };
						this->m_sub_id = ( i == 2 ) ? ( this->m_id ^ 0x77711ull ) : ( this->m_id ^ 0x77722ull );

						if ( i == 2 )
						{
							xui::overlays::add(
								std::make_unique<wear_sub_overlay>( this->m_sub_id, sub_anchor, this->m_def ) );
						}
						else
						{
							xui::overlays::add(
								std::make_unique<seed_sub_overlay>( this->m_sub_id, sub_anchor, this->m_def ) );
						}
					}
					else if ( i == 4 )
					{
						skin_map( ).erase( this->m_def );

						this->m_closing = true;

						if ( this->m_sub_id != xui::null_id )
						{
							xui::overlays::close( this->m_sub_id );
						}
					}

					return true;
				}

				return true;
			}

			void render( const xui::style& style, const xui::input_state& input ) override
			{
				if ( this->m_sub_id != xui::null_id )
				{
					xui::overlays::touch( this->m_sub_id );
				}

				const auto dt = xdraw::delta_time( );
				const auto popup = this->get_popup( );
				auto& dl = xdraw::get( xdraw::layer::top );

				const auto speed = this->m_closing ? 18.0f : 16.0f;
				const auto target = this->m_closing ? 0.0f : 1.0f;
				this->m_open_anim += ( target - this->m_open_anim ) * std::min( speed * dt, 1.0f );

				if ( this->m_open_anim < 0.01f && this->m_closing )
				{
					this->m_closed = true;
					return;
				}

				const auto ease_t = xui::ease::out_cubic( this->m_open_anim );
				const auto alpha_mult = ease_t;
				const auto animated_h = popup.h * ease_t;
				const auto pr = style.popup_rounding;

				auto bg = style.popup_bg;
				bg.a = static_cast<std::uint8_t>( bg.a * alpha_mult );
				auto border = xui::lighten( style.popup_border, 1.1f );
				border.a = static_cast<std::uint8_t>( border.a * alpha_mult );

				xui::draw::themed_panel( dl, popup.x, popup.y, popup.w, animated_h, bg, border, style, 0.65f, !this->m_closing,
										 static_cast<std::uint8_t>( 210.0f * alpha_mult ) );

				dl.push_clip( popup.x, popup.y, popup.w, animated_h );

				const auto it = skin_map( ).find( this->m_def );

				for ( auto i = 0; i < k_item_count; ++i )
				{
					const auto ir = this->get_item_rect( popup, i );
					const auto item_delay = i * 0.04f;
					const auto item_progress = std::clamp(
						( this->m_open_anim - item_delay ) / ( 1.0f - std::min( item_delay, 0.3f ) ), 0.0f, 1.0f );
					auto& ia = this->m_item_anims[ i ];
					ia = std::min( ia + 20.0f * dt, item_progress );

					const auto item_ease = xui::ease::out_cubic( ia );
					const auto item_alpha = item_ease * alpha_mult;
					const auto slide = ( 1.0f - item_ease ) * 6.0f;

					if ( i == 0 )
					{
						char header[ 128 ]{ };
						if ( !this->m_skin_name.empty( ) )
						{
							std::snprintf( header, sizeof( header ), "%s | %s", this->m_weapon_name.c_str( ),
										   this->m_skin_name.c_str( ) );
						}
						else
						{
							std::snprintf( header, sizeof( header ), "%s", this->m_weapon_name.c_str( ) );
						}

						auto col = style.text;
						col.a = static_cast<std::uint8_t>( col.a * item_alpha );

						const auto trunc = xui::truncate( header, ir.w - 16.0f );
						const auto [ tw, th ] = xdraw::measure_text( trunc );
						dl.text( ir.x + 8.0f, ir.y + ( k_item_h - th ) * 0.5f + slide, trunc, col );
						continue;
					}

					if ( i == k_item_count - 1 )
					{
						auto sep = style.separator;
						sep.a = static_cast<std::uint8_t>( sep.a * item_alpha );
						dl.line( ir.x + 6.0f, ir.y + slide, ir.right( ) - 6.0f, ir.y + slide, sep, 1.0f );
					}

					const auto is_hovered = !this->m_closing && ir.contains( input.mouse_x, input.mouse_y );
					auto& ha = this->m_hover_anims[ i ];
					ha += ( ( is_hovered ? 1.0f : 0.0f ) - ha ) * std::min( 18.0f * dt, 1.0f );

					if ( ha > 0.01f )
					{
						auto hov = style.combo_popup_item_hovered;
						hov.a = static_cast<std::uint8_t>( hov.a * item_alpha * ha );
						const auto first = ( i == 1 );
						const auto last = ( i == k_item_count - 1 );
						dl.rect_filled( ir.x, ir.y + slide, ir.w, ir.h, hov,
										xdraw::corner_radius{ first ? pr : 0.0f, first ? pr : 0.0f, last ? pr : 0.0f,
															  last ? pr : 0.0f } );
					}

					if ( i == k_item_count - 1 )
					{
						auto col = xdraw::color{ 235, 75, 75, 230 };
						col = xui::lerp( col, xdraw::color{ 255, 100, 100, 255 }, ha );
						col.a = static_cast<std::uint8_t>( col.a * item_alpha );

						const auto [ tw, th ] = xdraw::measure_text( "remove skin" );
						dl.text( ir.x + 8.0f, ir.y + ( k_item_h - th ) * 0.5f + slide, "remove skin", col );
						continue;
					}

					static constexpr const char* labels[]{ "", "stattrak", "wear", "seed" };

					std::string value;
					if ( it != skin_map( ).end( ) )
					{
						if ( i == 1 )
						{
							value = it->second.stattrak ? "on" : "off";
						}
						else if ( i == 2 )
						{
							value = format_wear( it->second.wear );
						}
						else if ( i == 3 )
						{
							value = std::to_string( it->second.seed );
						}
					}
					else
					{
						value = "-";
					}

					auto label_col = style.text_dim;
					label_col.a = static_cast<std::uint8_t>( label_col.a * item_alpha );

					auto val_col = style.text;
					val_col = xui::lerp( val_col, xui::lighten( val_col, 1.3f ), ha );
					val_col.a = static_cast<std::uint8_t>( val_col.a * item_alpha );

					const auto [ lw, lh ] = xdraw::measure_text( labels[ i ] );
					dl.text( ir.x + 8.0f, ir.y + ( k_item_h - lh ) * 0.5f + slide, labels[ i ], label_col );

					const auto [ vw, vh ] = xdraw::measure_text( value );
					dl.text( ir.right( ) - vw - 8.0f, ir.y + ( k_item_h - vh ) * 0.5f + slide, value, val_col );
				}

				dl.pop_clip( );
			}

		private:
			static constexpr auto k_item_count{ 5 };
			static constexpr auto k_item_h{ 24.0f };
			static constexpr auto k_pad{ 4.0f };
			static constexpr auto k_popup_w{ 200.0f };

			[[nodiscard]] xui::rect get_popup( ) const
			{
				const auto h = k_pad * 2.0f + k_item_h * static_cast<float>( k_item_count );
				return { this->m_anchor.x, this->m_anchor.y, k_popup_w, h };
			}

			[[nodiscard]] xui::rect get_item_rect( const xui::rect& popup, int index ) const
			{
				return { popup.x + k_pad, popup.y + k_pad + static_cast<float>( index ) * k_item_h,
						 popup.w - k_pad * 2.0f, k_item_h };
			}

			std::int16_t m_def{ };
			std::string m_weapon_name{ };
			std::string m_skin_name{ };
			std::uintptr_t m_sub_id{ xui::null_id };
			float m_open_anim{ };
			std::array<float, 5> m_hover_anims{ };
			std::array<float, 5> m_item_anims{ };
		};

		static inline void draw_agent_team_card( const xui::rect& card, int team, float fade_alpha )
		{
			auto& econ = features::changer::g_econ_item_system;
			auto& dl = xui::draw::current( );
			const auto& input = xui::ctx( ).input;

			const auto& sel = settings::g_changer.agents;
			const auto selected_def = ( team == 3 ) ? sel.ct_def : sel.t_def;
			const auto def = ( selected_def != 0 ) ? econ.find_def( selected_def ) : nullptr;
			const auto custom_enabled = team == 3 ? sel.ct_custom.value : sel.t_custom.value;
			const auto& custom_path = team == 3 ? sel.ct_model : sel.t_model;
			const auto has_selection = custom_enabled ? !custom_path.empty( ) : def != nullptr;

			const features::changer::econ_item_system::item_def* default_agent{ nullptr };

			for ( const auto a : econ.agents( ) )
			{
				const auto agent_team = a->team( );
				if ( agent_team == team || agent_team == 0 )
				{
					default_agent = a;
					break;
				}
			}

			const auto image_h = std::floor( card.h * k_image_h_ratio );
			const auto hovered = !xui::ctx( ).overlay_blocking( ) && input.in_rect( card );
			const auto hover_anim = xui::anim::lerp( xui::fnv1a( "ateam" ) + static_cast<std::uintptr_t>( team ),
													 hovered ? 1.0f : 0.0f, 14.0f );

			auto card_bg = tokens::col_card;
			card_bg = xui::lerp( card_bg, xui::lighten( card_bg, 1.4f ), hover_anim * 0.5f );
			card_bg.a = static_cast<std::uint8_t>( card_bg.a * fade_alpha );
			xdraw::color bcol{ 0, 0, 0, 0 };
			if ( has_selection )
			{
				bcol = tokens::col_accent;
				bcol.a = static_cast<std::uint8_t>( bcol.a * fade_alpha );
			}
			draw_skin_card_frame( dl, card, card_bg, bcol, 1.0f );

			const auto img_source = def ? def : default_agent;
			if ( img_source && !custom_enabled )
			{
				const auto img = econ.get_skin_image( img_source->image_inventory );
				if ( img )
				{
					const auto target_h = image_h - 12.0f;
					const auto aspect = static_cast<float>( img->width ) / static_cast<float>( img->height );
					auto iw = target_h * aspect;
					auto ih = target_h;

					if ( iw > card.w - 12.0f )
					{
						iw = card.w - 12.0f;
						ih = iw / aspect;
					}

					const auto ix = std::floor( card.x + ( card.w - iw ) * 0.5f );
					const auto iy = std::floor( card.y + ( image_h - ih ) * 0.5f );
					const auto alpha = def ? 255.0f : 100.0f;
					const auto tint = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( alpha * fade_alpha ) };

					dl.image( ix, iy, iw, ih, img->srv.get( ), tint );
				}
			}

			const auto name_y = card.y + image_h + k_rarity_bar_h + 4.0f;
			const auto label = custom_enabled && !custom_path.empty( )
								   ? custom_agents::utf8( std::filesystem::path( custom_path ).stem( ) )
							   : !custom_enabled && def ? def->localized_name
														: std::string{ team == 3 ? "CT" : "T" };
			if ( custom_enabled )
			{
				const char* status = "MODEL";
				if ( !custom_path.empty() ) {
					std::string reference;
					const auto reference_name = team == 3 ? "customplayer_ct_map_based" : "customplayer_t_map_based";
					for ( const auto& item : econ.item_defs() ) if ( item.name == reference_name && item.team() == team ) {
						if ( !reference.empty() ) { reference.clear(); break; }
						reference = item.model_player;
					}
					const auto checked = features::changer::custom_agent::check( custom_path, reference );
					if ( checked == features::changer::custom_agent::validation::pending ) status = "checking";
					else if ( checked == features::changer::custom_agent::validation::invalid ) status = "incompatible";
				}
				const auto [ tw, th ] = xdraw::measure_text( status );
				dl.text( card.x + ( card.w - tw ) * 0.5f, card.y + ( image_h - th ) * 0.5f, status,
						 xdraw::color{ tokens::col_text_dim.r, tokens::col_text_dim.g, tokens::col_text_dim.b,
									   static_cast<std::uint8_t>( 180.0f * fade_alpha ) } );
			}

			auto ncol = xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim );
			ncol.a = static_cast<std::uint8_t>( ncol.a * fade_alpha );

			const auto ntrunc = xui::truncate( label, card.w - 12.0f );
			const auto [ nw, nh ] = xdraw::measure_text( ntrunc );
			dl.text( std::floor( card.x + ( card.w - nw ) * 0.5f ), std::floor( name_y ), ntrunc, ncol );

			if ( has_selection )
			{
				const auto team_label = ( team == 3 ) ? "CT" : "T";
				auto team_col = tokens::col_text_dim;
				team_col.a = static_cast<std::uint8_t>( 180.0f * fade_alpha );
				dl.text( card.x + 6.0f, card.y + 4.0f, team_label, team_col );
			}

			if ( hovered && input.mouse_clicked )
			{
				skins_ui.browsing_agent_team = team;
				request_page( skins_page::browser, 0 );
			}
		}

		static inline void draw_weapon_card( const xui::rect& card,
											 const features::changer::econ_item_system::item_def* def,
											 float fade_alpha )
		{
			auto& econ = features::changer::g_econ_item_system;
			auto& dl = xui::draw::current( );
			const auto& input = xui::ctx( ).input;

			const auto applied_it = skin_map( ).find( def->def_index );
			const auto is_skinned = ( applied_it != skin_map( ).end( ) );

			const auto pk = ( is_skinned && applied_it->second.paint_kit_id != 0 )
								? econ.find_paint_kit( applied_it->second.paint_kit_id )
								: nullptr;
			const auto rarity = pk ? econ.combined_rarity( def->def_index, applied_it->second.paint_kit_id ) : 0;
			const auto rarity_col = k_rarity_colors[ std::clamp( rarity, 0, 7 ) ];

			const auto image_h = std::floor( card.h * k_image_h_ratio );

			const auto hovered = !xui::ctx( ).overlay_blocking( ) && input.in_rect( card );
			const auto hover_anim = xui::anim::lerp(
				xui::fnv1a( "wcard" ) + static_cast<std::uintptr_t>( def->def_index ), hovered ? 1.0f : 0.0f, 14.0f );

			auto card_bg = tokens::col_card;
			card_bg = xui::lerp( card_bg, xui::lighten( card_bg, 1.4f ), hover_anim * 0.5f );
			card_bg.a = static_cast<std::uint8_t>( card_bg.a * fade_alpha );
			xdraw::color bcol{ 0, 0, 0, 0 };
			if ( is_skinned )
			{
				if ( pk )
				{
					bcol = rarity_col;
					bcol.a = static_cast<std::uint8_t>( ( 100.0f + 80.0f * hover_anim ) * fade_alpha );
				}
				else
				{
					bcol = tokens::col_accent;
					bcol.a = static_cast<std::uint8_t>( bcol.a * fade_alpha );
				}
			}
			draw_skin_card_frame( dl, card, card_bg, bcol, 1.0f );

			const auto img = ( is_skinned && pk )
								 ? econ.get_skin_image( def->def_index, applied_it->second.paint_kit_id )
								 : econ.get_skin_image( def->image_inventory );
			if ( img )
			{
				const auto target_h = image_h - 12.0f;
				const auto aspect = static_cast<float>( img->width ) / static_cast<float>( img->height );
				auto iw = target_h * aspect;
				auto ih = target_h;

				if ( iw > card.w - 12.0f )
				{
					iw = card.w - 12.0f;
					ih = iw / aspect;
				}

				const auto ix = std::floor( card.x + ( card.w - iw ) * 0.5f );
				const auto iy = std::floor( card.y + ( image_h - ih ) * 0.5f );
				const auto tint = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( 255.0f * fade_alpha ) };

				dl.image( ix, iy, iw, ih, img->srv.get( ), tint );
			}
			else if ( def->category == features::changer::econ_item_system::item_category::glove && !img )
			{
				for ( const auto& skin : econ.skins( ) )
				{
					if ( skin.def_index != def->def_index )
					{
						continue;
					}

					const auto fallback_img = econ.get_skin_image( def->def_index, skin.paint_kit_id );
					if ( fallback_img )
					{
						const auto target_h = image_h - 12.0f;
						const auto aspect =
							static_cast<float>( fallback_img->width ) / static_cast<float>( fallback_img->height );
						auto iw = target_h * aspect;
						auto ih = target_h;

						if ( iw > card.w - 12.0f )
						{
							iw = card.w - 12.0f;
							ih = iw / aspect;
						}

						const auto ix = std::floor( card.x + ( card.w - iw ) * 0.5f );
						const auto iy = std::floor( card.y + ( image_h - ih ) * 0.5f );
						const auto tint =
							xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( 150.0f * fade_alpha ) };

						dl.image( ix, iy, iw, ih, fallback_img->srv.get( ), tint );
						break;
					}
				}
			}

			if ( pk )
			{
				auto bar = rarity_col;
				bar.a = static_cast<std::uint8_t>( bar.a * fade_alpha );
				dl.rect_filled( card.x + 6.0f, card.y + image_h, card.w - 12.0f, k_rarity_bar_h, bar );
			}

			const auto name_y = card.y + image_h + k_rarity_bar_h + 4.0f;

			if ( pk )
			{
				auto skin_col = rarity_col;
				skin_col.a = static_cast<std::uint8_t>( 200.0f * fade_alpha );

				const auto skin_trunc = xui::truncate( pk->localized_name, card.w - 12.0f );
				const auto [ sw, sh ] = xdraw::measure_text( skin_trunc );
				dl.text( std::floor( card.x + ( card.w - sw ) * 0.5f ), std::floor( name_y ), skin_trunc, skin_col );
			}
			else
			{
				auto ncol = xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim );
				ncol.a = static_cast<std::uint8_t>( ncol.a * fade_alpha );

				const auto ntrunc = xui::truncate( def->localized_name, card.w - 12.0f );
				const auto [ nw2, nh2 ] = xdraw::measure_text( ntrunc );
				dl.text( std::floor( card.x + ( card.w - nw2 ) * 0.5f ), std::floor( name_y ), ntrunc, ncol );
			}

			if ( is_skinned && !pk )
			{
				constexpr auto badge{ 14.0f };
				const auto bx = card.right( ) - badge - 4.0f;
				const auto by = card.y + 4.0f;

				auto badge_bg = tokens::col_accent;
				badge_bg.a = static_cast<std::uint8_t>( badge_bg.a * fade_alpha );
				dl.rect_filled( bx, by, badge, badge, badge_bg, xdraw::corner_radius{ badge * 0.5f } );

				const auto cx = bx + badge * 0.5f;
				const auto cy = by + badge * 0.5f;
				const auto check = xdraw::color{ tokens::col_dark.r, tokens::col_dark.g, tokens::col_dark.b,
												 static_cast<std::uint8_t>( 255.0f * fade_alpha ) };

				const std::array<float, 6> pts{ cx - badge * 0.20f, cy,
												cx - badge * 0.05f, cy + badge * 0.18f,
												cx + badge * 0.25f, cy - badge * 0.18f };

				dl.polyline( pts, check, false, 1.5f );
			}

			if ( !hovered )
			{
				return;
			}

			if ( input.mouse_clicked )
			{
				if ( def->category == features::changer::econ_item_system::item_category::agent )
				{
					if ( is_skinned )
					{
						skin_map( ).erase( def->def_index );
					}
					else
					{
						for ( const auto* a : econ.agents( ) )
						{
							skin_map( ).erase( a->def_index );
						}

						auto& a = skin_map( )[ def->def_index ];
						a.paint_kit_id = 0;
						a.wear = 0.0f;
						a.seed = 0;
						a.stattrak = false;
					}
				}
				else
				{
					request_page( skins_page::browser, def->def_index );
				}

				return;
			}

			if ( input.rmb_clicked && is_skinned && pk )
			{
				const auto ctx_id = xui::fnv1a( "skin_ctx" ) ^ static_cast<std::uintptr_t>( def->def_index );

				if ( xui::overlays::is_open( ctx_id ) )
				{
					xui::overlays::close( ctx_id );
				}
				else
				{
					const auto anchor = xui::rect{ input.mouse_x, input.mouse_y, 0.0f, 0.0f };
					xui::overlays::add( std::make_unique<skin_context_overlay>(
						ctx_id, anchor, def->def_index, def->localized_name, pk->localized_name ) );
				}
			}
		}

		static inline void draw_agent_tile( const xui::rect& card,
											const features::changer::econ_item_system::item_def* def, bool is_equipped,
											float fade_alpha )
		{
			auto& econ = features::changer::g_econ_item_system;
			auto& dl = xui::draw::current( );
			const auto& input = xui::ctx( ).input;

			const auto image_h = std::floor( card.h * k_image_h_ratio );

			const auto hovered =
				skins_ui.current == skins_ui.target && !xui::ctx( ).overlay_blocking( ) && input.in_rect( card );
			const auto hover_anim = xui::anim::lerp(
				xui::fnv1a( "atile" ) + static_cast<std::uintptr_t>( def->def_index ), hovered ? 1.0f : 0.0f, 14.0f );

			auto card_bg = tokens::col_card;
			card_bg = xui::lerp( card_bg, xui::lighten( card_bg, 1.4f ), hover_anim * 0.5f );
			card_bg.a = static_cast<std::uint8_t>( card_bg.a * fade_alpha );
			xdraw::color bcol{ 0, 0, 0, 0 };
			if ( is_equipped )
			{
				bcol = tokens::col_accent;
				bcol.a = static_cast<std::uint8_t>( bcol.a * fade_alpha );
			}
			draw_skin_card_frame( dl, card, card_bg, bcol, 1.5f );

			const auto img = econ.get_skin_image( def->image_inventory );
			if ( img )
			{
				const auto target_h = image_h - 12.0f;
				const auto aspect = static_cast<float>( img->width ) / static_cast<float>( img->height );
				auto iw = target_h * aspect;
				auto ih = target_h;

				if ( iw > card.w - 12.0f )
				{
					iw = card.w - 12.0f;
					ih = iw / aspect;
				}

				const auto ix = std::floor( card.x + ( card.w - iw ) * 0.5f );
				const auto iy = std::floor( card.y + ( image_h - ih ) * 0.5f );
				const auto tint = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( 255.0f * fade_alpha ) };

				dl.image( ix, iy, iw, ih, img->srv.get( ), tint );
			}

			const auto name_y = card.y + image_h + k_rarity_bar_h + 4.0f;

			auto ncol = xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim );
			ncol.a = static_cast<std::uint8_t>( ncol.a * fade_alpha );

			const auto ntrunc = xui::truncate( def->localized_name, card.w - 12.0f );
			const auto [ nw, nh ] = xdraw::measure_text( ntrunc );
			dl.text( std::floor( card.x + ( card.w - nw ) * 0.5f ), std::floor( name_y ), ntrunc, ncol );

			if ( is_equipped )
			{
				constexpr auto badge{ 14.0f };
				const auto bx = card.right( ) - badge - 4.0f;
				const auto by = card.y + 4.0f;

				auto badge_bg = tokens::col_accent;
				badge_bg.a = static_cast<std::uint8_t>( badge_bg.a * fade_alpha );
				dl.rect_filled( bx, by, badge, badge, badge_bg, xdraw::corner_radius{ badge * 0.5f } );

				const auto cx = bx + badge * 0.5f;
				const auto cy = by + badge * 0.5f;
				const auto check = xdraw::color{ tokens::col_dark.r, tokens::col_dark.g, tokens::col_dark.b,
												 static_cast<std::uint8_t>( 255.0f * fade_alpha ) };

				const std::array<float, 6> pts{ cx - badge * 0.20f, cy,
												cx - badge * 0.05f, cy + badge * 0.18f,
												cx + badge * 0.25f, cy - badge * 0.18f };

				dl.polyline( pts, check, false, 1.5f );
			}

			if ( hovered && input.mouse_clicked )
			{
				auto& target = ( skins_ui.browsing_agent_team == 3 ) ? settings::g_changer.agents.ct_def
																	 : settings::g_changer.agents.t_def;

				if ( is_equipped )
				{
					target = 0;
				}
				else
				{
					target = def->def_index;
				}

				request_page( skins_page::grid );
			}
		}

		struct custom_inspect_state {
			bool pressed{ }, held{ }, moved{ };
			std::uint64_t pressed_at{ }, last_seen{ };
			std::string pressed_path;
			custom_agents::model model;
		};
		custom_inspect_state custom_inspect{ };
		constexpr std::uint64_t k_custom_inspect_hold_ms{ 180 };

		static inline void update_custom_inspect( const custom_agents::model* hovered, std::string& selected )
		{
			const auto& input = xui::ctx( ).input;
			const auto now = game_path::ticks( );
			auto& inspect = custom_inspect;

			if ( now - inspect.last_seen > 1000 || xui::ctx( ).overlay_blocking( ) )
			{
				inspect = { };
			}
			inspect.last_seen = now;
			if ( input.mouse_clicked && hovered )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				xui::ctx( ).pending_window_drag = xui::null_id;
				inspect.pressed = true;
				inspect.held = inspect.moved = false;
				inspect.pressed_at = now;
				inspect.pressed_path = hovered->path;
				inspect.model = *hovered;
			}
			if ( inspect.pressed && input.mouse_down )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				xui::ctx( ).pending_window_drag = xui::null_id;
				if ( hovered )
				{
					inspect.moved |= hovered->path != inspect.pressed_path;
					if ( inspect.model.path != hovered->path )
					{
						inspect.model = *hovered;
					}
				}
				inspect.held |= now - inspect.pressed_at >= k_custom_inspect_hold_ms;
			}
			if ( inspect.pressed && !input.mouse_down )
			{
				inspect.held |= now - inspect.pressed_at >= k_custom_inspect_hold_ms;

				if ( input.mouse_released && !inspect.held && !inspect.moved && hovered &&
					 hovered->path == inspect.pressed_path )
				{
					selected = selected == hovered->path ? std::string{ } : hovered->path;
					request_page( skins_page::grid );
				}
				inspect = { };
			}
		}

		static inline void draw_custom_inspect( const xui::rect& menu_bounds, float fade_alpha, float menu_reveal )
		{
			const auto& inspect = custom_inspect;
			if ( !inspect.pressed || !xui::ctx( ).input.mouse_down || fade_alpha < .95f )
			{
				return;
			}
			const auto elapsed = game_path::ticks( ) - inspect.pressed_at;
			if ( elapsed < 100 )
			{
				return;
			}

			auto& previews = native_preview::g_preview;
			const native_preview::visual_options options{ .walk_start_fraction = 0.7f };
			auto image = previews.inspect( inspect.model.path, inspect.pressed_at, {}, options );
			if ( !inspect.held )
			{
				return;
			}

			const auto sharp = bool( image );

			if ( !image )
			{
				image = previews.request( inspect.model.path );
			}
			const auto [ screen_w, screen_h ] = xdraw::viewport_size( );
			if ( screen_w < 160 || screen_h < 200 )
			{
				return;
			}
			const auto right_space = screen_w - menu_bounds.right( ) - 24.f;
			const auto left_space = menu_bounds.x - 24.f;
			float w = std::min( 336.f, static_cast<float>( screen_w ) - 24.f );
			float h = std::min( 488.f, static_cast<float>( screen_h ) - 24.f );
			float x;
			if ( right_space >= 220.f )
			{
				w = std::min( w, right_space );
				x = menu_bounds.right( ) + 12.f;
			}
			else if ( left_space >= 220.f )
			{
				w = std::min( w, left_space );
				x = menu_bounds.x - w - 12.f;
			}
			else
			{
				x = static_cast<float>( screen_w ) - w - 12.f;
			}
			const auto y = std::clamp( menu_bounds.y + ( menu_bounds.h - h ) * .5f, 12.f,
									   static_cast<float>( screen_h ) - h - 12.f );
			const auto time = static_cast<float>( game_path::ticks( ) % 60000 ) / 1000.f;
			const auto bob = std::sin( time * 2.15f ) * 5.f;
			const auto reveal =
				std::clamp( ( static_cast<float>( elapsed ) - static_cast<float>( k_custom_inspect_hold_ms ) ) / 160.f, 0.f,
							1.f ) *
				menu_reveal;
			auto color = [ & ]( int r, int g, int b, int a ) {
				return xdraw::color{ static_cast<uint8_t>( r ), static_cast<uint8_t>( g ), static_cast<uint8_t>( b ),
									 static_cast<uint8_t>( a * reveal ) };
			};
			auto theme = [ & ]( xdraw::color base, int alpha ) {
				base.a = static_cast<uint8_t>( alpha * reveal );
				return base;
			};
			auto& dl = xdraw::get( xdraw::layer::top );

			dl.push_clip_absolute( 0.f, 0.f, static_cast<float>( screen_w ), static_cast<float>( screen_h ) );
			const auto& style = xui::ctx( ).style;
			auto background = style.window_bg;
			background.a = static_cast<uint8_t>( background.a * reveal );
			auto border = style.border_thickness > 0.f ? style.window_border : xdraw::color{ 0, 0, 0, 0 };
			border.a = static_cast<uint8_t>( border.a * reveal );
			xui::draw::themed_panel( dl, x, y, w, h, background, border, style, 0.85f, true,
									 static_cast<uint8_t>( 255.0f * reveal ) );
			const auto cx = x + w * .5f;
			const auto ground_y = y + h - 83.f;

			for ( int i = 18; i >= 0; --i )
			{
				const auto t = i / 18.f;
				const auto radius = std::sqrt( std::max( 0.f, 1.f - t * t ) ) * w * .28f;
				const auto glow_alpha = static_cast<int>( 15.f * ( 1.f - t ) );
				dl.line( cx - radius, ground_y + i * .6f, cx + radius, ground_y + i * .6f,
						 theme( tokens::col_accent, glow_alpha ), 1.4f );
				if ( i )
				{
					dl.line( cx - radius, ground_y - i * .6f, cx + radius, ground_y - i * .6f,
							 theme( tokens::col_accent, glow_alpha ), 1.4f );
				}
			}
			for ( int i = 0; i < 5; ++i )
			{
				const auto px = x + 28.f + ( w - 56.f ) * ( i + .5f ) / 5.f + std::sin( time * .6f + i ) * 7.f;
				const auto py = y + 65.f + std::fmod( time * 9.f + i * 61.f, h - 160.f );
				dl.circle_filled( px, py, 1.f, theme( tokens::col_accent, 26 ), 8 );
			}
			if ( image && image->texture )
			{
				const auto area_h = h - 132.f;
				const auto scale = std::min( ( w - 32.f ) / image->width, area_h / image->height );
				const auto iw = image->width * scale, ih = image->height * scale;
				dl.image( cx - iw * .5f, y + 54.f + ( area_h - ih ) * .5f + ( sharp ? 0.f : bob ), iw, ih,
						  image->texture.get( ), color( 255, 255, 255, 255 ) );
			}
			else
			{
				const auto label = previews.inspection_status( inspect.model.path );
				const auto tw = xdraw::measure_text( label ).first;
				dl.text( cx - tw * .5f, y + h * .45f, label, theme( tokens::col_text_dim, 130 ) );
			}
			dl.line( x + 18.f, y + h - 65.f, x + w - 18.f, y + h - 65.f, theme( tokens::col_text_dim, 24 ), 1.f );
			const auto name = xui::truncate( inspect.model.name, w - 32.f );
			dl.text( cx - xdraw::measure_text( name ).first * .5f, y + h - 49.f, name, theme( tokens::col_text, 235 ) );
			const auto detail_failed =
				std::string_view{ previews.inspection_status( inspect.model.path ) } == "animation unavailable" ||
				std::string_view{ previews.inspection_status( inspect.model.path ) } == "preview unavailable";
			const auto hint = detail_failed ? "animation unavailable" : sharp ? "release to close" : "loading model";
			( void )detail_failed;
			dl.text( cx - xdraw::measure_text( hint ).first * .5f, y + h - 27.f, hint,
					 theme( tokens::col_text_dim, 95 ) );
			dl.pop_clip( );
		}

		static inline void draw_custom_agent( const xui::rect& card, const custom_agents::model& model, const std::string& selected, float fade_alpha )
		{
			auto& dl = xui::draw::current( );
			const auto& input = xui::ctx( ).input;
			const auto hovered =
				skins_ui.current == skins_ui.target && !xui::ctx( ).overlay_blocking( ) && input.in_rect( card );
			const auto equipped = selected == model.path;
			const auto hover = xui::anim::lerp( xui::fnv1a( model.path ), hovered ? 1.0f : 0.0f, 14.0f );
			auto bg = xui::lerp( tokens::col_card, xui::lighten( tokens::col_card, 1.4f ), hover * 0.5f );
			bg.a = static_cast<std::uint8_t>( bg.a * fade_alpha );
			xdraw::color bcol{ 0, 0, 0, 0 };
			if ( equipped )
			{
				bcol = tokens::col_accent;
				bcol.a = static_cast<std::uint8_t>( bcol.a * fade_alpha );
			}
			draw_skin_card_frame( dl, card, bg, bcol, 1.0f );
			auto text = tokens::col_text;
			text.a = static_cast<std::uint8_t>( text.a * fade_alpha );
			auto dim = tokens::col_text_dim;
			dim.a = static_cast<std::uint8_t>( dim.a * fade_alpha );
			const auto image_h = std::max( 0.f, card.h - 34.f );
			const auto show_preview = fade_alpha > .95f;
			const auto load_preview = show_preview || skins_ui.current == skins_ui.target;
			const auto* preview = load_preview ? native_preview::g_preview.request( model.path ) : nullptr;
			const auto* image = show_preview ? preview : nullptr;
			if ( image && image->texture && image->width > 0 && image->height > 0 )
			{
				const auto scale = std::min( ( card.w - 12.f ) / image->width, ( image_h - 8.f ) / image->height );
				if ( scale > 0.f )
				{
					const auto w = image->width * scale, h = image->height * scale;
					dl.image( std::floor( card.x + ( card.w - w ) * .5f ), std::floor( card.y + ( image_h - h ) * .5f ),
							  w, h, image->texture.get( ),
							  xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( 255.f * fade_alpha ) } );
				}
			}
			if ( !image && show_preview )
			{
				const auto status = native_preview::g_preview.status( model.path );
				const auto label = xui::truncate( status, card.w - 12.f );
				const auto label_w = xdraw::measure_text( label ).first;
				dl.text( std::floor( card.x + ( card.w - label_w ) * .5f ), card.y + image_h * .5f - 6.f, label, dim );
			}
			const auto name = xui::truncate( model.name, card.w - 12.f );
			const auto name_w = xdraw::measure_text( name ).first;
			dl.text( std::floor( card.x + ( card.w - name_w ) * .5f ), card.y + image_h + 3.f, name, text );
			auto folder = model.folder;
			if ( folder.starts_with( "characters/models/" ) )
			{
				folder.erase( 0, 18 );
			}
			folder = xui::truncate( folder, card.w - 12.f );
			const auto folder_w = xdraw::measure_text( folder ).first;
			dl.text( std::floor( card.x + ( card.w - folder_w ) * .5f ), card.bottom( ) - 15.f, folder, dim );
		}

		static inline void draw_skin_tile( const xui::rect& card,
										   const features::changer::econ_item_system::paint_kit* pk,
										   const features::changer::econ_item_system::item_def* weapon,
										   int current_kit_id, float fade_alpha )
		{
			auto& econ = features::changer::g_econ_item_system;
			auto& dl = xui::draw::current( );
			const auto& input = xui::ctx( ).input;

			const auto rarity = weapon ? econ.combined_rarity( weapon->def_index, pk->id ) : pk->rarity;
			const auto rarity_col = k_rarity_colors[ std::clamp( rarity, 0, 7 ) ];

			const auto image_h = std::floor( card.h * k_image_h_ratio );

			const auto is_equipped = ( pk->id == current_kit_id );
			const auto hovered = !xui::ctx( ).overlay_blocking( ) && input.in_rect( card );
			const auto hover_anim = xui::anim::lerp( xui::fnv1a( "scard" ) + static_cast<std::uintptr_t>( pk->id ),
													 hovered ? 1.0f : 0.0f, 14.0f );

			auto card_bg = tokens::col_card;
			card_bg = xui::lerp( card_bg, xui::lighten( card_bg, 1.4f ), hover_anim * 0.5f );
			card_bg.a = static_cast<std::uint8_t>( card_bg.a * fade_alpha );
			xdraw::color bcol{ 0, 0, 0, 0 };
			if ( is_equipped )
			{
				bcol = tokens::col_accent;
				bcol.a = static_cast<std::uint8_t>( bcol.a * fade_alpha );
			}
			draw_skin_card_frame( dl, card, card_bg, bcol, 1.5f );

			const auto img = weapon ? econ.get_skin_image( weapon->def_index, pk->id ) : nullptr;
			if ( img )
			{
				const auto target_h = image_h - 12.0f;
				const auto aspect = static_cast<float>( img->width ) / static_cast<float>( img->height );
				auto iw = target_h * aspect;
				auto ih = target_h;

				if ( iw > card.w - 12.0f )
				{
					iw = card.w - 12.0f;
					ih = iw / aspect;
				}

				const auto ix = std::floor( card.x + ( card.w - iw ) * 0.5f );
				const auto iy = std::floor( card.y + ( image_h - ih ) * 0.5f );
				const auto tint = xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( 255.0f * fade_alpha ) };

				dl.image( ix, iy, iw, ih, img->srv.get( ), tint );
			}
			else
			{
				auto ph_col = xui::darken( tokens::col_card, 0.7f );
				ph_col.a = static_cast<std::uint8_t>( 100.0f * fade_alpha );
				dl.rect_filled( card.x + 6.0f, card.y + 6.0f, card.w - 12.0f, image_h - 12.0f, ph_col,
								xdraw::corner_radius{ 4.0f } );
			}

			auto bar = rarity_col;
			bar.a = static_cast<std::uint8_t>( bar.a * fade_alpha );
			dl.rect_filled( card.x + 6.0f, card.y + image_h, card.w - 12.0f, k_rarity_bar_h, bar );

			auto name_col = xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim );
			name_col.a = static_cast<std::uint8_t>( name_col.a * fade_alpha );

			const auto name_trunc = xui::truncate( pk->localized_name, card.w - 12.0f );
			const auto [ nw, nh ] = xdraw::measure_text( name_trunc );
			const auto name_y = card.y + image_h + k_rarity_bar_h + 4.0f;
			dl.text( std::floor( card.x + ( card.w - nw ) * 0.5f ), std::floor( name_y ), name_trunc, name_col );

			if ( is_equipped )
			{
				constexpr auto badge{ 14.0f };
				const auto bx = card.right( ) - badge - 4.0f;
				const auto by = card.y + 4.0f;

				auto badge_bg = tokens::col_accent;
				badge_bg.a = static_cast<std::uint8_t>( badge_bg.a * fade_alpha );
				dl.rect_filled( bx, by, badge, badge, badge_bg, xdraw::corner_radius{ badge * 0.5f } );

				const auto cx = bx + badge * 0.5f;
				const auto cy = by + badge * 0.5f;
				const auto check = xdraw::color{ tokens::col_dark.r, tokens::col_dark.g, tokens::col_dark.b,
												 static_cast<std::uint8_t>( 255.0f * fade_alpha ) };

				const std::array<float, 6> pts{ cx - badge * 0.20f, cy,
												cx - badge * 0.05f, cy + badge * 0.18f,
												cx + badge * 0.25f, cy - badge * 0.18f };

				dl.polyline( pts, check, false, 1.5f );
			}

			if ( hovered && input.mouse_clicked )
			{
				if ( is_equipped )
				{
					const auto browsing_def = econ.find_def( skins_ui.browsing_def );
					if ( !browsing_def )
					{
						return;
					}

					skin_map( ).erase( skins_ui.browsing_def );
					return;
				}
				else
				{
					const auto browsing_def = econ.find_def( skins_ui.browsing_def );
					if ( browsing_def )
					{
						if ( browsing_def->category == features::changer::econ_item_system::item_category::knife )
						{
							for ( const auto* k : econ.knives( ) )
							{
								skin_map( ).erase( k->def_index );
							}
						}
						else if ( browsing_def->category == features::changer::econ_item_system::item_category::glove )
						{
							for ( const auto* g : econ.gloves( ) )
							{
								skin_map( ).erase( g->def_index );
							}
						}
					}

					auto& a = skin_map( )[ skins_ui.browsing_def ];
					a.paint_kit_id = pk->id;
					a.wear = 0.01f;
					a.seed = 0;
					a.stattrak = false;
				}
			}
		}

	} // namespace detail

	void menu::draw_skins( float group_w ) const
	{
		if ( !features::changer::g_econ_item_system.initialize( ) )
		{
			xui::layout::set_cursor( m_body_x - m_x, m_body_y - m_y );
			if ( xui::begin_child( "##skins_catalog_missing", m_body_w, m_body_h, true ) )
			{
				xui::text( "Inventory catalog unavailable", tokens::col_text_dim );
				xui::end_child( );
			}
			return;
		}
		static auto last_subtab{ -1 };
		if ( this->m_subtab != last_subtab )
		{
			last_subtab = this->m_subtab;
			detail::custom_inspect = { };
			detail::skins_ui.current = detail::skins_page::grid;
			detail::skins_ui.target = detail::skins_page::grid;
			detail::skins_ui.fade = 1.0f;
			detail::skins_ui.browsing_agent_team = 0;
			detail::skins_ui.search_buf.clear( );
		}

		auto& econ = features::changer::g_econ_item_system;
		auto& dl = xui::draw::current( );
		const auto& s = xui::ctx( ).style;
		const auto& input = xui::ctx( ).input;

		const auto wx = this->m_x;
		const auto wy = this->m_y;
		const auto content_x = this->m_body_x;
		const auto body_y = this->m_body_y;
		const auto content_w = this->m_body_w;
		const auto body_h = this->m_body_h;

		const auto dt = xdraw::delta_time( );
		const auto leaving_page = detail::skins_ui.current != detail::skins_ui.target;
		if ( leaving_page || detail::skins_ui.current != detail::skins_page::browser )
		{
			detail::custom_inspect = { };
		}

		detail::skins_ui.fade =
			std::clamp( detail::skins_ui.fade + ( leaving_page ? -1.0f : 1.0f ) * dt * 6.0f, 0.0f, 1.0f );

		if ( detail::skins_ui.fade == 0.0f && leaving_page )
		{
			detail::skins_ui.current = detail::skins_ui.target;

			if ( detail::skins_ui.current == detail::skins_page::grid )
			{
				detail::skins_ui.browsing_agent_team = 0;
				detail::skins_ui.search_buf.clear( );
			}
			detail::skins_ui.fade = 0.0f;
		}

		const auto fade_alpha = xui::ease::out_cubic( std::clamp( detail::skins_ui.fade, 0.0f, 1.0f ) );

		xui::layout::set_cursor( content_x - wx, body_y - wy );

		if ( detail::skins_ui.current == detail::skins_page::grid )
		{
			if ( !xui::begin_child( "##skins_grid", content_w, body_h, true ) )
			{
				return;
			}

			const auto win = xui::layout::current_window( );
			const auto inner_w = win->bounds.w - s.window_pad_x * 2.0f;

			const auto total_gap = ( detail::k_columns - 1 ) * detail::k_card_gap;
			const auto card_w = std::floor( ( inner_w - total_gap ) / static_cast<float>( detail::k_columns ) );
			const auto card_h = std::floor( card_w * ( detail::k_card_h_ref / detail::k_card_w_ref ) );

			const auto grid_w = card_w * detail::k_columns + total_gap;
			const auto offset_x = std::max( 0.0f, ( inner_w - grid_w ) * 0.5f );

			if ( this->m_subtab == 3 )
			{
				const auto base_x = win->bounds.x + s.window_pad_x + offset_x;
				const auto base_y = win->bounds.y + s.window_pad_y - win->scroll_y;

				const auto ct_card = xui::rect{ base_x, base_y, card_w, card_h };
				const auto t_card = xui::rect{ base_x + card_w + detail::k_card_gap, base_y, card_w, card_h };

				detail::draw_agent_team_card( ct_card, 3, fade_alpha );
				detail::draw_agent_team_card( t_card, 2, fade_alpha );

				xui::layout::item( inner_w, card_h );
				xui::layout::item( inner_w, 10.0f );

				xui::checkbox( "custom player model (both teams)", settings::g_changer.custom_player_model_override );
				{
					static std::string cpm_search{ };
					const float avail_w = xui::layout::avail( ).first;
					xui::text_input( "##cpm_search", cpm_search, 64, "search custom player models..." );
					const auto models = custom_agents::list( );
					const auto query = utf8_text::lower( cpm_search );
					const float list_h = std::max( 120.0f, body_h - card_h - 125.0f );
					if ( xui::begin_child( "##cpm_list", avail_w, list_h, true ) )
					{
						auto& cdl = xui::draw::current( );
						const auto& inp = xui::ctx( ).input;
						const float row_w = xui::layout::avail( ).first;
						int shown = 0;
						if ( models )
						{
							for ( const auto& item : *models )
							{
								if ( !query.empty( ) && item.search.find( query ) == std::string::npos ) continue;
								const auto row = xui::layout::item( row_w, 22.0f );
								const bool sel = ( settings::g_changer.custom_player_model_path.value == item.path );
								const bool hov = inp.in_rect( row );
								if ( hov && inp.mouse_clicked )
								{
									settings::g_changer.custom_player_model_path.value = item.path;
									settings::g_changer.custom_player_model_override.value = true;
								}
								if ( s.tui_mode )
								{
									if ( sel )
										cdl.rect_filled( row.x, row.y, row.w, row.h, s.accent.alpha( 235 ), xdraw::corner_radius{ 0.0f } );
									else if ( hov )
										cdl.rect_filled( row.x, row.y, row.w, row.h, s.accent.alpha( 34 ), xdraw::corner_radius{ 0.0f } );
									const auto col = sel ? s.checkbox_mark_icon : ( hov ? s.text : s.text_dim );
									if ( sel || hov ) cdl.text( row.x + 4.0f, row.y + 4.0f, ">", sel ? col : s.accent );
									cdl.text( row.x + 14.0f, row.y + 4.0f, xui::truncate( item.name, row.w - 18.0f ), col );
								}
								else
								{
									const float rr = s.chamfer > 0.0f ? 0.0f : 4.0f;
									if ( sel )
										cdl.rect_filled( row.x, row.y, row.w, row.h, s.accent.alpha( 65 ), xdraw::corner_radius{ rr } );
									else if ( hov )
										cdl.rect_filled( row.x, row.y, row.w, row.h, s.button_hovered.alpha( 130 ), xdraw::corner_radius{ rr } );
									cdl.text( row.x + 6.0f, row.y + 4.0f, xui::truncate( item.name, row.w - 12.0f ),
											  sel ? s.accent : ( hov ? s.text : s.text_dim ) );
								}
								++shown;
							}
						}
						if ( shown == 0 )
						{
							const auto row = xui::layout::item( row_w, 22.0f );
							cdl.text( row.x + 6.0f, row.y + 4.0f,
									  custom_agents::scanning.load( ) ? "scanning..." : "no models found in game/csgo/characters/models", s.text_dim );
						}
						xui::end_child( );
					}
					if ( xui::button( "refresh##cpm", 90.0f, 22.0f ) )
					{
						custom_agents::next_scan.store( 0, std::memory_order_relaxed );
					}
				}

				xui::end_child( );
				return;
			}

			if ( this->m_subtab == 0 || this->m_subtab == 1 )
			{
				xui::checkbox( "custom weapon model", settings::g_changer.custom_weapon_model_enabled );
				if ( xui::begin_popup( "##custom_weapon_model_popup", 290.0f ) )
				{
					static std::string cwm_search{ };
					static std::vector<std::pair<std::string, std::string>> weapon_models;
					static bool weapon_scanned = false;
					const auto scan_weapons = []( ) {
						weapon_models.clear( );
						if ( const auto root = game_path::csgo_directory( ) )
						{
							for ( const char* sub : { "weapons", "models/weapons" } )
							{
								std::error_code ec;
								const auto dir = *root / sub;
								if ( !std::filesystem::exists( dir, ec ) ) continue;
								for ( std::filesystem::recursive_directory_iterator it( dir, std::filesystem::directory_options::skip_permission_denied, ec ), end;
									  !ec && it != end; it.increment( ec ) )
								{
									if ( !it->is_regular_file( ec ) || ec ) continue;
									const auto ext = utf8_text::lower( it->path( ).extension( ).string( ) );
									if ( ext != ".vmdl_c" ) continue;
									auto rel = custom_agents::utf8( it->path( ).lexically_relative( *root ) );
									if ( rel.size( ) > 2 ) rel.resize( rel.size( ) - 2 );
									weapon_models.emplace_back( custom_agents::utf8( it->path( ).stem( ) ), std::move( rel ) );
								}
							}
						}
						std::sort( weapon_models.begin( ), weapon_models.end( ) );
						weapon_scanned = true;
					};
					if ( !weapon_scanned ) scan_weapons( );

					xui::text_input( "##cwm_search", cwm_search, 64, "search weapon models..." );
					const auto query = utf8_text::lower( cwm_search );
					const float list_w = xui::layout::avail( ).first;
					if ( xui::begin_child( "##cwm_list", list_w, 160.0f, true ) )
					{
						auto& cdl = xui::draw::current( );
						const auto& inp = xui::ctx( ).input;
						const float row_w = xui::layout::avail( ).first;
						int shown = 0;
						for ( const auto& [ name, path ] : weapon_models )
						{
							if ( !query.empty( ) && utf8_text::lower( path ).find( query ) == std::string::npos ) continue;
							const auto row = xui::layout::item( row_w, 22.0f );
							const bool sel = ( settings::g_changer.custom_weapon_model_path.value == path );
							const bool hov = inp.in_rect( row );
							if ( hov && inp.mouse_clicked )
							{
								settings::g_changer.custom_weapon_model_path.value = path;
								settings::g_changer.custom_weapon_model_enabled.value = true;
							}
							if ( s.tui_mode )
							{
								if ( sel )
									cdl.rect_filled( row.x, row.y, row.w, row.h, s.accent.alpha( 235 ), xdraw::corner_radius{ 0.0f } );
								else if ( hov )
									cdl.rect_filled( row.x, row.y, row.w, row.h, s.accent.alpha( 34 ), xdraw::corner_radius{ 0.0f } );
								const auto col = sel ? s.checkbox_mark_icon : ( hov ? s.text : s.text_dim );
								if ( sel || hov ) cdl.text( row.x + 4.0f, row.y + 4.0f, ">", sel ? col : s.accent );
								cdl.text( row.x + 14.0f, row.y + 4.0f, xui::truncate( name, row.w - 18.0f ), col );
							}
							else
							{
								const float rr = s.chamfer > 0.0f ? 0.0f : 4.0f;
								if ( sel )
									cdl.rect_filled( row.x, row.y, row.w, row.h, s.accent.alpha( 65 ), xdraw::corner_radius{ rr } );
								else if ( hov )
									cdl.rect_filled( row.x, row.y, row.w, row.h, s.button_hovered.alpha( 130 ), xdraw::corner_radius{ rr } );
								cdl.text( row.x + 6.0f, row.y + 4.0f, xui::truncate( name, row.w - 12.0f ),
										  sel ? s.accent : ( hov ? s.text : s.text_dim ) );
							}
							++shown;
						}
						if ( shown == 0 )
						{
							const auto row = xui::layout::item( row_w, 22.0f );
							cdl.text( row.x + 6.0f, row.y + 4.0f, "no weapon .vmdl_c in game/csgo/weapons", s.text_dim );
						}
						xui::end_child( );
					}
					if ( xui::button( "refresh##cwm", list_w, 22.0f ) ) scan_weapons( );
					xui::end_popup( );
				}
				xui::layout::item( inner_w, 4.0f );
			}

			const auto& weapons = detail::select_weapons( this->m_subtab );

			std::unordered_set<std::int16_t> defs_with_skins;
			for ( const auto& skin : econ.skins( ) )
			{
				defs_with_skins.insert( skin.def_index );
			}

			std::vector<const features::changer::econ_item_system::item_def*> items;
			items.reserve( weapons.size( ) );

			for ( const auto* w : weapons )
			{
				if ( ( w->category == features::changer::econ_item_system::item_category::knife ||
					   w->category == features::changer::econ_item_system::item_category::glove ) &&
					 !defs_with_skins.contains( w->def_index ) )
				{
					continue;
				}

				if ( !w->image_inventory.empty( ) || defs_with_skins.contains( w->def_index ) )
				{
					items.push_back( w );
				}
			}

			const auto rows = ( static_cast<int>( items.size( ) ) + detail::k_columns - 1 ) / detail::k_columns;
			const auto total_h = rows * card_h + ( rows > 0 ? ( rows - 1 ) * detail::k_card_gap : 0.0f );

			const auto base_x = win->bounds.x + s.window_pad_x + offset_x;
			const auto base_y = win->bounds.y + win->cursor_y - win->scroll_y;

			xui::layout::item( inner_w, total_h );

			for ( auto i = 0; i < static_cast<int>( items.size( ) ); ++i )
			{
				const auto col = i % detail::k_columns;
				const auto row = i / detail::k_columns;

				const auto cx = std::floor( base_x + col * ( card_w + detail::k_card_gap ) );
				const auto cy = std::floor( base_y + row * ( card_h + detail::k_card_gap ) );

				if ( cy + card_h < win->bounds.y || cy > win->bounds.bottom( ) )
				{
					continue;
				}

				const auto card = xui::rect{ cx, cy, card_w, card_h };
				detail::draw_weapon_card( card, items[ i ], fade_alpha );
			}

			xui::end_child( );
		}
		else
		{
			const auto preview_h = 224.0f;
			const auto preview = econ.find_def( detail::skins_ui.browsing_def );
			const auto preview_rect = xui::rect{ content_x, body_y, content_w, preview_h };
			const auto preview_hovered = !xui::ctx( ).overlay_blocking( ) && input.in_rect( preview_rect );

			if ( input.mouse_clicked && preview_hovered )
			{
				detail::skins_ui.preview_dragging = true;
				detail::skins_ui.preview_drag_start_x = input.mouse_x;
				detail::skins_ui.preview_drag_start_y = input.mouse_y;
				detail::skins_ui.preview_drag_base_y = detail::skins_ui.preview_pan_y;
			}
			if ( !input.mouse_down )
			{
				detail::skins_ui.preview_dragging = false;
			}
			if ( detail::skins_ui.preview_dragging )
			{
				detail::skins_ui.preview_pan_x += ( input.mouse_x - detail::skins_ui.preview_drag_start_x ) * 0.55f;
				detail::skins_ui.preview_drag_start_x = input.mouse_x;
				detail::skins_ui.preview_pan_y = std::clamp(
					detail::skins_ui.preview_drag_base_y + ( input.mouse_y - detail::skins_ui.preview_drag_start_y ) * 0.35f,
					-75.0f, 75.0f );
				features::changer::g_panorama_preview.set_rotation( detail::skins_ui.preview_pan_x,
																	detail::skins_ui.preview_pan_y );
			}
			if ( preview_hovered && input.scroll_delta != 0.0f )
			{
				detail::skins_ui.preview_zoom = std::clamp( detail::skins_ui.preview_zoom + input.scroll_delta * 0.1f, 0.75f, 1.85f );
			}
			if ( ( preview_hovered && ( input.mouse_clicked || input.mouse_down ) ) || detail::skins_ui.preview_dragging )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				xui::ctx( ).pending_window_drag = xui::null_id;
			}

			xui::draw::themed_panel( dl, preview_rect.x, preview_rect.y, preview_rect.w, preview_rect.h,
									 tokens::col_card, s.child_border, s, 0.72f, false, 0 );
			if ( preview )
			{
				const auto applied_preview_it = detail::skin_map( ).find( detail::skins_ui.browsing_def );
				const auto equipped_kit_id =
					( applied_preview_it != detail::skin_map( ).end( ) ) ? applied_preview_it->second.paint_kit_id : -1;
				const auto active_kit_id = equipped_kit_id;
				const features::changer::econ_item_system::paint_kit* active_pk = nullptr;
				if ( active_kit_id >= 0 )
				{
					for ( const auto& pk : econ.paint_kits( ) )
					{
						if ( pk.id == active_kit_id )
						{
							active_pk = &pk;
							break;
						}
					}
				}
				const auto area_x = preview_rect.x + 1.0f;
				const auto area_y = preview_rect.y + 1.0f;
				const auto area_w = std::max( 40.0f, preview_rect.w - 2.0f );
				const auto area_h = std::max( 40.0f, preview_rect.h - 2.0f );
				dl.push_clip( area_x, area_y, area_w, area_h );

				features::changer::panorama_preview_frame live_3d{};
				if ( preview )
				{
					const auto seed = ( applied_preview_it != detail::skin_map( ).end( ) ) ? applied_preview_it->second.seed : 0;
					const auto wear = ( applied_preview_it != detail::skin_map( ).end( ) ) ? applied_preview_it->second.wear : 0.001f;
					features::changer::g_panorama_preview.request( preview->def_index, std::max( 0, active_kit_id ), seed, wear );
					live_3d = features::changer::g_panorama_preview.get_frame( );
				}

				if ( live_3d.texture && live_3d.width > 0 && live_3d.height > 0 )
				{
					const float vis_w = std::max( 1.0f, static_cast<float>( live_3d.width ) * live_3d.uv_x );
					const float vis_h = std::max( 1.0f, static_cast<float>( live_3d.height ) * live_3d.uv_y );
					const auto base_scale = std::max( area_w / vis_w, area_h / vis_h );
					const auto scale = base_scale * detail::skins_ui.preview_zoom;
					const auto iw = vis_w * scale;
					const auto ih = vis_h * scale;
					dl.image_uv( std::floor( area_x + ( area_w - iw ) * 0.5f ),
								 std::floor( area_y + ( area_h - ih ) * 0.5f ), iw, ih,
								 live_3d.texture.get( ), 0.0f, 0.0f, live_3d.uv_x, live_3d.uv_y,
								 xdraw::color{ 255, 255, 255, 255 } );
				}
				dl.pop_clip( );

				const auto title = xui::truncate( preview->localized_name, 160.0f );
				dl.text( preview_rect.x + 14.0f, preview_rect.y + 12.0f, title, tokens::col_text );
				if ( active_pk )
				{
					const auto skin_title = xui::truncate( active_pk->localized_name, 160.0f );
					const auto rarity = econ.combined_rarity( preview->def_index, active_pk->id );
					const auto rarity_col = detail::k_rarity_colors[ std::clamp( rarity, 0, 7 ) ];
					dl.text( preview_rect.x + 14.0f, preview_rect.y + 30.0f, skin_title, rarity_col );
					dl.rect_filled( preview_rect.x + 14.0f, preview_rect.y + 50.0f, 48.0f, 2.5f, rarity_col );
				}
				else
				{
					dl.text( preview_rect.x + 14.0f, preview_rect.y + 30.0f, "inspect", tokens::col_text_dim );
				}

				const char* hint = live_3d.texture ? "drag to rotate  |  scroll zoom"
												   : features::changer::g_panorama_preview.status_text( );
				dl.text( preview_rect.x + 14.0f, preview_rect.bottom( ) - 22.0f, hint,
						 tokens::col_text_dim.alpha( 160 ) );
			}

			const auto list_y = body_y + preview_h + 10.0f;
			const auto list_h = std::max( 120.0f, body_h - preview_h - 10.0f );
			xui::layout::set_cursor( content_x - wx, list_y - wy );
			if ( !xui::begin_child( "##skins_browser", content_w, list_h, true ) )
			{
				return;
			}

			const auto win = xui::layout::current_window( );
			const auto inner_w = win->bounds.w - s.window_pad_x * 2.0f;

			const auto total_gap = ( detail::k_columns - 1 ) * detail::k_card_gap;
			const auto card_w = std::floor( ( inner_w - total_gap ) / static_cast<float>( detail::k_columns ) );
			const auto card_h = std::floor( card_w * ( detail::k_card_h_ref / detail::k_card_w_ref ) );

			const auto grid_w = card_w * detail::k_columns + total_gap;
			const auto offset_x = std::max( 0.0f, ( inner_w - grid_w ) * 0.5f );

			constexpr auto bar_h{ 26.0f };
			const auto bar_x = win->bounds.x + s.window_pad_x;
			const auto bar_y = win->bounds.y + s.window_pad_y - win->scroll_y;
			const auto controls_y = bar_y;

			const auto back_w{ 60.0f };
			const auto back_rect = xui::rect{ bar_x, controls_y, back_w, bar_h };
			const auto back_hovered = !xui::ctx( ).overlay_blocking( ) && input.in_rect( back_rect );
			const auto back_hover = xui::anim::lerp( xui::fnv1a( "skin_back" ), back_hovered ? 1.0f : 0.0f, 14.0f );

			if ( back_hovered && input.mouse_clicked )
			{
				detail::request_page( detail::skins_page::grid );
			}

			auto back_bg = s.tui_mode ? xui::lerp( s.button_bg, s.accent, back_hover ) : xui::lerp( s.button_bg, s.button_hovered, back_hover );
			xui::draw::themed_control( dl, back_rect.x, back_rect.y, back_rect.w, back_rect.h, back_bg,
									   xui::lerp( s.button_border, s.accent, back_hover ), s, s.button_rounding, back_hover );

			const char* back_lbl = s.tui_mode ? "[back]" : "back";
			const auto [ bw, bh ] = xdraw::measure_text( back_lbl );
			auto back_text = s.tui_mode ? xui::lerp( s.text, s.checkbox_mark_icon, back_hover ) : xui::lerp( s.text_dim, s.text, back_hover );
			dl.text( std::floor( back_rect.x + ( back_rect.w - bw ) * 0.5f ), std::floor( back_rect.y + ( back_rect.h - bh ) * 0.5f ),
					 back_lbl, back_text );

			auto search_x = back_rect.right( ) + 6.0f;
			if ( detail::skins_ui.browsing_agent_team != 0 )
			{
				const auto team = detail::skins_ui.browsing_agent_team;
				auto& custom = team == 3 ? settings::g_changer.agents.ct_custom : settings::g_changer.agents.t_custom;
				search_x += 6.0f;
				xui::layout::set_cursor( search_x - win->bounds.x,
										 controls_y + ( bar_h - s.checkbox_size ) * 0.5f - win->bounds.y );
				if ( xui::checkbox( team == 3 ? "custom models##agents_ct" : "custom models##agents_t", custom ) )
				{
					win->scroll_y = 0.0f;
				}
				search_x += s.checkbox_size + s.item_spacing_x + xdraw::measure_text( "custom models" ).first + 12.0f;
			}
			xui::layout::set_cursor( search_x - win->bounds.x, controls_y - win->bounds.y );
			xui::text_input( "##skin_search", detail::skins_ui.search_buf, 64, "search..." );

			const auto grid_top_y = controls_y + bar_h + 12.0f;
			const auto base_x = win->bounds.x + s.window_pad_x + offset_x;

			if ( detail::skins_ui.browsing_agent_team != 0 )
			{
				const auto team = detail::skins_ui.browsing_agent_team;
				auto& selection = settings::g_changer.agents;
				auto& custom = team == 3 ? selection.ct_custom : selection.t_custom;
				const auto agent_top_y = grid_top_y;
				const auto agent_header_h = agent_top_y - bar_y;
				const auto search_lower = utf8_text::lower( detail::skins_ui.search_buf );
				if ( !custom.value )
				{
					detail::custom_inspect = { };
				}

				if ( custom.value )
				{
					const auto models = custom_agents::list( );
					static std::shared_ptr<const custom_agents::catalog> filtered_source;
					static std::string filtered_search;
					static std::vector<std::size_t> filtered;
					static custom_agents::catalog display_models;
					static std::size_t inventory_count{ };

					const auto display_changed =
						models != filtered_source || inventory_count != econ.item_defs( ).size( );
					if ( display_changed )
					{
						display_models = *models;
						for ( auto& model : display_models )
						{
							model.image_inventory = econ.inventory_image_for_model( model.path );
						}

						std::stable_sort( display_models.begin( ), display_models.end( ),
										  []( const auto& a, const auto& b ) {
											  const auto a_preview = !a.preview.empty( ) || !a.image_inventory.empty( );
											  const auto b_preview = !b.preview.empty( ) || !b.image_inventory.empty( );
											  return a_preview != b_preview ? a_preview : a.path < b.path;
										  } );

						filtered_source = models;
						inventory_count = econ.item_defs( ).size( );
					}

					if ( display_changed || filtered_search != search_lower )
					{
						filtered.clear( );
						filtered.reserve( display_models.size( ) );
						for ( std::size_t i = 0; i < display_models.size( ); ++i )
						{
							if ( search_lower.empty( ) ||
								 display_models[ i ].search.find( search_lower ) != std::string::npos )
							{
								filtered.push_back( i );
							}
						}
						filtered_search = search_lower;
					}

					constexpr auto gap = detail::k_card_gap;
					const auto tile_w = card_w;
					const auto row_h = tile_w;
					const auto rows =
						( static_cast<int>( filtered.size( ) ) + detail::k_columns - 1 ) / detail::k_columns;
					const auto grid_h = rows ? rows * ( row_h + gap ) - gap : row_h;
					xui::layout::set_cursor( s.window_pad_x, s.window_pad_y );
					xui::layout::item( inner_w, agent_header_h + grid_h );
					auto& selected = team == 3 ? selection.ct_model : selection.t_model;
					const auto first_row = std::max(
						0, static_cast<int>( std::floor( ( win->bounds.y - agent_top_y ) / ( row_h + gap ) ) ) );
					const auto last_row = std::min( rows,
						static_cast<int>( std::ceil( ( win->bounds.bottom( ) - agent_top_y ) / ( row_h + gap ) ) ) );
					const auto end = std::min( static_cast<int>( filtered.size( ) ), last_row * detail::k_columns );
					const custom_agents::model* inspect_hovered = nullptr;
					if ( fade_alpha > .95f && detail::skins_ui.current == detail::skins_ui.target &&
						 !xui::ctx( ).overlay_blocking( ) && input.in_rect( win->bounds ) )
					{
						for ( int i = first_row * detail::k_columns; i < end; ++i )
						{
							const auto cy = agent_top_y + ( i / detail::k_columns ) * ( row_h + gap );
							const auto tile =
								xui::rect{ base_x + ( i % detail::k_columns ) * ( tile_w + gap ), cy, tile_w, row_h };
							if ( input.in_rect( tile ) )
							{
								inspect_hovered = &display_models[ filtered[ i ] ];
								break;
							}
						}
					}
					detail::update_custom_inspect( inspect_hovered, selected );
					detail::draw_custom_inspect( xui::rect{ wx, wy, this->m_w, this->m_h }, fade_alpha,
												 xui::ease::out_cubic( std::clamp( this->m_open_anim, 0.f, 1.f ) ) );
					for ( int i = first_row * detail::k_columns; i < end; ++i )
					{
						const auto y = agent_top_y + ( i / detail::k_columns ) * ( row_h + gap );
						if ( y + row_h < win->bounds.y || y > win->bounds.bottom( ) )
						{
							continue;
						}
						const auto card =
							xui::rect{ base_x + ( i % detail::k_columns ) * ( tile_w + gap ), y, tile_w, row_h };
						detail::draw_custom_agent( card, display_models[ filtered[ i ] ], selected, fade_alpha );
					}
					if ( filtered.empty( ) )
					{
						dl.text( bar_x, agent_top_y + 8.0f,
								 models->empty( )
									 ? ( custom_agents::scanning.load( ) ? "loading custom models"
																		 : "no custom models found in csgo" )
									 : "no matching models",
								 s.text_dim );
					}
					win->content_h = ( s.window_pad_y + agent_header_h + grid_h ) - win->scroll_y;
					xui::end_child( );
					return;
				}

				std::vector<const features::changer::econ_item_system::item_def*> agent_items;
				for ( const auto* a : econ.agents( ) )
				{
					const auto agent_team = a->team( );
					if ( agent_team != 0 && agent_team != detail::skins_ui.browsing_agent_team )
					{
						continue;
					}

					if ( !search_lower.empty( ) )
					{
						const auto n = utf8_text::lower( a->localized_name );

						if ( n.find( search_lower ) == std::string::npos )
						{
							continue;
						}
					}

					agent_items.push_back( a );
				}

				const auto rows =
					( static_cast<int>( agent_items.size( ) ) + detail::k_columns - 1 ) / detail::k_columns;
				const auto grid_h = rows * card_h + ( rows > 0 ? ( rows - 1 ) * detail::k_card_gap : 0.0f );

				xui::layout::set_cursor( s.window_pad_x, s.window_pad_y );
				xui::layout::item( inner_w, ( agent_header_h ) + grid_h );

				const auto& sel = settings::g_changer.agents;
				const auto current_agent = ( detail::skins_ui.browsing_agent_team == 3 ) ? sel.ct_def : sel.t_def;

				for ( auto i = 0; i < static_cast<int>( agent_items.size( ) ); ++i )
				{
					const auto col = i % detail::k_columns;
					const auto row = i / detail::k_columns;

					const auto cx = std::floor( base_x + col * ( card_w + detail::k_card_gap ) );
					const auto cy = std::floor( agent_top_y + row * ( card_h + detail::k_card_gap ) );

					if ( cy + card_h < win->bounds.y || cy > win->bounds.bottom( ) )
					{
						continue;
					}

					const auto card = xui::rect{ cx, cy, card_w, card_h };
					detail::draw_agent_tile( card, agent_items[ i ], agent_items[ i ]->def_index == current_agent,
											 fade_alpha );
				}

				win->content_h = ( s.window_pad_y + agent_header_h + grid_h ) - win->scroll_y;
				xui::end_child( );
				return;
			}

			const auto weapon = econ.find_def( detail::skins_ui.browsing_def );

			std::unordered_set<int> valid_kits;
			for ( const auto& skin : econ.skins( ) )
			{
				if ( skin.def_index == detail::skins_ui.browsing_def )
				{
					valid_kits.insert( skin.paint_kit_id );
				}
			}

			const auto search_lower = utf8_text::lower( detail::skins_ui.search_buf );

			std::vector<const features::changer::econ_item_system::paint_kit*> kits;
			kits.reserve( valid_kits.size( ) );

			for ( const auto& pk : econ.paint_kits( ) )
			{
				if ( valid_kits.find( pk.id ) == valid_kits.end( ) )
				{
					continue;
				}

				if ( !search_lower.empty( ) )
				{
					const auto n = utf8_text::lower( pk.localized_name );

					if ( n.find( search_lower ) == std::string::npos )
					{
						continue;
					}
				}

				kits.push_back( &pk );
			}

			const auto rows = ( static_cast<int>( kits.size( ) ) + detail::k_columns - 1 ) / detail::k_columns;
			const auto grid_h = rows * card_h + ( rows > 0 ? ( rows - 1 ) * detail::k_card_gap : 0.0f );

			const auto reserved_h = ( bar_h + 12.0f ) + grid_h;
			xui::layout::set_cursor( s.window_pad_x, s.window_pad_y );
			xui::layout::item( inner_w, reserved_h );

			const auto applied_it = detail::skin_map( ).find( detail::skins_ui.browsing_def );
			const auto current_kit =
				( applied_it != detail::skin_map( ).end( ) ) ? applied_it->second.paint_kit_id : -1;

			detail::skins_ui.hovered_kit_id = -1;
			for ( auto i = 0; i < static_cast<int>( kits.size( ) ); ++i )
			{
				const auto col = i % detail::k_columns;
				const auto row = i / detail::k_columns;

				const auto cx = std::floor( base_x + col * ( card_w + detail::k_card_gap ) );
				const auto cy = std::floor( grid_top_y + row * ( card_h + detail::k_card_gap ) );

				if ( cy + card_h < win->bounds.y || cy > win->bounds.bottom( ) )
				{
					continue;
				}

				const auto card = xui::rect{ cx, cy, card_w, card_h };
				if ( !xui::ctx( ).overlay_blocking( ) && input.in_rect( card ) )
				{
					detail::skins_ui.hovered_kit_id = kits[ i ]->id;
				}
				detail::draw_skin_tile( card, kits[ i ], weapon, current_kit, fade_alpha );
			}

			const auto total_content_h = s.window_pad_y + bar_h + 12.0f + grid_h;
			win->content_h = total_content_h - win->scroll_y;

			xui::end_child( );
		}
	}

} // namespace rendering
