
// ================================================================================
// TG: @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#include <pch/platform.hpp>
#include <core/settings.hpp>
#include <utilities/utf8_text.hpp>
#include <core/rendering/rendering.hpp>
#include <core/features/changer/panorama_preview.hpp>
#include <utilities/steam/steam.hpp>
namespace rendering {

	namespace detail {

		[[nodiscard]] static std::string to_lower_copy( std::string_view v )
		{
			return utf8_text::lower( v );
		}

		[[nodiscard]] static int parse_weapon_subtab( const std::string& category_lower )
		{
			if ( category_lower.find( "pistols" ) != std::string::npos )
			{
				return 0;
			}
			if ( category_lower.find( "smg" ) != std::string::npos )
			{
				return 1;
			}
			if ( category_lower.find( "rifles" ) != std::string::npos )
			{
				return 2;
			}
			if ( category_lower.find( "shotguns" ) != std::string::npos )
			{
				return 3;
			}
			if ( category_lower.find( "snipers" ) != std::string::npos )
			{
				return 4;
			}
			if ( category_lower.find( "lmg" ) != std::string::npos )
			{
				return 5;
			}
			return 0;
		}

		[[nodiscard]] static std::pair<int, int> map_category_to_tab( const std::string& category_lower )
		{
			if ( category_lower.find( "ragebot" ) != std::string::npos ||
				 category_lower.find( "anti aim" ) != std::string::npos ||
				 category_lower.find( "peek assistance" ) != std::string::npos ||
				 category_lower.find( "zeusbot" ) != std::string::npos || category_lower == "other 'bots'" ||
				 category_lower.find( "knifebot" ) != std::string::npos ||
				 category_lower.find( "autos" ) != std::string::npos )
			{
				return { 0, parse_weapon_subtab( category_lower ) };
			}

			if ( category_lower.find( "legitbot" ) != std::string::npos )
			{
				return { 1, parse_weapon_subtab( category_lower ) };
			}

			if ( category_lower.find( "enemy" ) != std::string::npos ||
				 category_lower.find( "player enemies" ) != std::string::npos )
			{
				return { 2, 0 };
			}
			if ( category_lower.find( "team" ) != std::string::npos ||
				 category_lower.find( "allies" ) != std::string::npos ||
				 category_lower.find( "teammate" ) != std::string::npos ||
				 category_lower.find( "friendly" ) != std::string::npos )
			{
				return { 2, 1 };
			}
			if ( category_lower.find( "local" ) != std::string::npos )
			{
				return { 2, 2 };
			}

			if ( category_lower.find( "chams" ) != std::string::npos &&
				 category_lower.find( "item" ) == std::string::npos )
			{
				return { 2, 0 };
			}
			if ( category_lower.find( "impacts" ) != std::string::npos ||
				 category_lower.find( "bullet" ) != std::string::npos ||
				 category_lower.find( "hit marker" ) != std::string::npos ||
				 category_lower.find( "trajectory" ) != std::string::npos ||
				 category_lower.find( "dlight" ) != std::string::npos ||
				 category_lower == "pen crosshair" )
			{
				return { 5, 1 };
			}
			if ( category_lower.find( "removals" ) != std::string::npos ||
				 category_lower.find( "camera" ) != std::string::npos ||
				 category_lower.find( "viewmodel" ) != std::string::npos )
			{
				return { 5, 2 };
			}
			if ( category_lower.find( "crosshair" ) != std::string::npos ||
				 category_lower.find( "scope overlay" ) != std::string::npos ||
				 category_lower.find( "velocity hud" ) != std::string::npos || category_lower == "hat" )
			{
				return { 5, 3 };
			}
			if ( category_lower == "other esp" || category_lower == "esp inferno" )
			{
				return { 3, 0 };
			}
			if ( category_lower.find( "scene" ) != std::string::npos ||
				 category_lower.find( "post process" ) != std::string::npos ||
				 category_lower.find( "ambience" ) != std::string::npos )
			{
				return { 3, 1 };
			}
			if ( category_lower.find( "weather" ) != std::string::npos )
			{
				return { 3, 1 };
			}
			if ( category_lower.find( "world" ) != std::string::npos ||
				 category_lower.find( "projectile" ) != std::string::npos ||
				 category_lower.find( "item" ) != std::string::npos ||
				 category_lower.find( "bomb" ) != std::string::npos ||
				 category_lower.find( "spectator" ) != std::string::npos )
			{
				return { 3, 0 };
			}

			if ( category_lower.find( "knife" ) != std::string::npos )
			{
				return { 4, 1 };
			}
			if ( category_lower.find( "glove" ) != std::string::npos )
			{
				return { 4, 2 };
			}
			if ( category_lower.find( "agent" ) != std::string::npos )
			{
				return { 4, 3 };
			}
			if ( category_lower.find( "skin" ) != std::string::npos ||
				 category_lower.find( "paint" ) != std::string::npos ||
				 category_lower.find( "sticker" ) != std::string::npos ||
				 category_lower.find( "wear" ) != std::string::npos )
			{
				return { 4, 0 };
			}

			if ( category_lower.find( "config" ) != std::string::npos )
			{
				return { 6, 0 };
			}

			return { 5, 0 };
		}

		static inline void draw_parallelogram( xdraw::draw_list& dl, float x, float y, float w, float h, float skew,
											   xdraw::color fill, xdraw::color border = xdraw::color{ 0, 0, 0, 0 },
											   float border_thick = 1.0f )
		{
			const float pts[ 8 ]{
				x + skew,     y,
				x + w,        y,
				x + w - skew, y + h,
				x,            y + h
			};
			if ( fill.a > 0 )
			{
				dl.convex_filled( pts, fill );
			}
			if ( border.a > 0 )
			{
				dl.polyline( pts, border, true, border_thick );
			}
		}

		static inline void draw_corner_brackets( xdraw::draw_list& dl, xdraw::draw_list& glow,
												 float x, float y, float w, float h, float len, xdraw::color col )
		{
			const auto gcol = col.alpha( static_cast<std::uint8_t>( col.a * 0.6f ) );
			const auto draw_pair = [&]( float x1, float y1, float x2, float y2 ) {
				dl.line( x1, y1, x2, y2, col, 1.5f );
				glow.line( x1, y1, x2, y2, gcol, 2.5f );
			};
			// Top-left
			draw_pair( x, y, x + len, y );
			draw_pair( x, y, x, y + len );
			// Top-right
			draw_pair( x + w - len, y, x + w, y );
			draw_pair( x + w, y, x + w, y + len );
			// Bottom-left
			draw_pair( x, y + h, x + len, y + h );
			draw_pair( x, y + h - len, x, y + h );
			// Bottom-right
			draw_pair( x + w - len, y + h, x + w, y + h );
			draw_pair( x + w, y + h - len, x + w, y + h );
		}

	} // namespace detail

	namespace svgs {

		constexpr auto logo =
			R"(<svg width="17" height="14" viewBox="0 0 17 14" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M0.148138 10.5306L7.19953 0.643266C7.81122 -0.214422 9.08773 -0.214422 9.69942 0.643266L16.7254 10.4949C17.099 11.0189 16.7236 11.7453 16.0792 11.7453H14.5344C14.1378 11.7453 13.7815 11.5036 13.6355 11.1356L11.5458 5.86857C11.4326 5.58318 11.1562 5.3957 10.8486 5.3957C10.7131 5.3957 10.6149 5.52457 10.651 5.65485L12.6899 12.9972C12.8299 13.5014 12.4499 14 11.9256 14H10.5367C10.2323 14 9.97322 13.7786 9.92648 13.4784L8.68012 4.66254C8.64757 4.45362 8.28767 4.45728 8.24676 4.66475L6.57384 13.5028C6.51683 13.7917 6.26301 14 5.96795 14H4.58215C4.04293 14 3.66094 13.4746 3.8282 12.9631L6.17936 5.7721C6.23588 5.59921 6.10678 5.4216 5.92452 5.4216H5.87377C5.57672 5.4216 5.30764 5.59658 5.1877 5.86781L2.81532 11.2326C2.65733 11.5899 2.29903 11.8169 1.9078 11.8076L0.775512 11.7808C0.139818 11.7656 -0.220464 11.0476 0.148214 10.5306H0.148138Z" fill="#111111"/> </svg>)";
		constexpr auto search =
			R"(<svg width="16" height="16" viewBox="0 0 16 16" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M2 6.66667C2 7.2795 2.12071 7.88634 2.35523 8.45252C2.58975 9.01871 2.93349 9.53316 3.36683 9.9665C3.80017 10.3998 4.31462 10.7436 4.88081 10.9781C5.447 11.2126 6.05383 11.3333 6.66667 11.3333C7.2795 11.3333 7.88634 11.2126 8.45252 10.9781C9.01871 10.7436 9.53316 10.3998 9.9665 9.9665C10.3998 9.53316 10.7436 9.01871 10.9781 8.45252C11.2126 7.88634 11.3333 7.2795 11.3333 6.66667C11.3333 6.05383 11.2126 5.447 10.9781 4.88081C10.7436 4.31462 10.3998 3.80017 9.9665 3.36683C9.53316 2.93349 9.01871 2.58975 8.45252 2.35523C7.88634 2.12071 7.2795 2 6.66667 2C6.05383 2 5.447 2.12071 4.88081 2.35523C4.31462 2.58975 3.80017 2.93349 3.36683 3.36683C2.93349 3.80017 2.58975 4.31462 2.35523 4.88081C2.12071 5.447 2 6.05383 2 6.66667Z" stroke="white" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"/><path d="M14 14L10 10" stroke="white" stroke-width="1.3" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto settings =
			R"(<svg width="14" height="14" viewBox="0 0 14 14" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M11.5937 3.65661C11.7942 3.77063 11.9607 3.93601 12.0761 4.13573C12.1914 4.33546 12.2514 4.56231 12.25 4.79294V9.04194C12.25 9.51386 11.9916 9.94903 11.5745 10.1783L7.637 12.6691C7.44179 12.7763 7.2227 12.8325 7 12.8325C6.7773 12.8325 6.55821 12.7763 6.363 12.6691L2.4255 10.1783C2.22143 10.0668 2.05107 9.90245 1.93224 9.70255C1.81341 9.50265 1.75047 9.2745 1.75 9.04194V4.79236C1.75 4.32044 2.00842 3.88586 2.4255 3.65661L6.363 1.33494C6.56398 1.22413 6.78975 1.16602 7.01925 1.16602C7.24875 1.16602 7.47452 1.22413 7.6755 1.33494L11.613 3.65661H11.5937Z" stroke="#111111" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"/><path d="M5.25 7C5.25 7.46413 5.43437 7.90925 5.76256 8.23744C6.09075 8.56563 6.53587 8.75 7 8.75C7.46413 8.75 7.90925 8.56563 8.23744 8.23744C8.56563 7.90925 8.75 7.46413 8.75 7C8.75 6.53587 8.56563 6.09075 8.23744 5.76256C7.90925 5.43437 7.46413 5.25 7 5.25C6.53587 5.25 6.09075 5.43437 5.76256 5.76256C5.43437 6.09075 5.25 6.53587 5.25 7Z" stroke="#111111" stroke-width="1.2" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto tab_rage =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M3.75 12C3.75 13.0834 3.96339 14.1562 4.37799 15.1571C4.7926 16.1581 5.40029 17.0675 6.16637 17.8336C6.93245 18.5997 7.84193 19.2074 8.84286 19.622C9.8438 20.0366 10.9166 20.25 12 20.25M20.25 12C20.25 10.9166 20.0366 9.8438 19.622 8.84286C19.2074 7.84193 18.5997 6.93245 17.8336 6.16637C17.0675 5.40029 16.1581 4.7926 15.1571 4.37799C14.1562 3.96339 13.0834 3.75 12 3.75C10.9166 3.75 9.8438 3.96339 8.84286 4.37799C7.84193 4.7926 6.93245 5.40029 6.16637 6.16637C5.40029 6.93245 4.7926 7.84193 4.37799 8.84286C3.96339 9.8438 3.75 10.9166 3.75 12M3.75 12H7.41667M12 20.25C13.0834 20.25 14.1562 20.0366 15.1571 19.622C16.1581 19.2074 17.0675 18.5997 17.8336 17.8336C18.5997 17.0675 19.2074 16.1581 19.622 15.1571C20.0366 14.1562 20.25 13.0834 20.25 12M12 20.25V17.5M20.25 12H17.5M12 3.75V7.41667" stroke="white" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto tab_legit =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M12 6.25C8.82436 6.25 6.25 8.82436 6.25 12C6.25 15.1756 8.82436 17.75 12 17.75C15.1756 17.75 17.75 15.1756 17.75 12C17.75 8.82436 15.1756 6.25 12 6.25Z" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/><path d="M12 4.25V6.25M12 17.75V19.75M4.25 12H6.25M17.75 12H19.75" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto tab_player =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M9.34933 15.375C7.00449 14.7241 4.98599 12.9889 3.29199 10.1665C5.49199 6.49979 8.24199 4.66646 11.542 4.66646C14.842 4.66646 17.592 6.49979 19.792 10.1665M9.70866 10.1665C9.70866 10.6527 9.90181 11.119 10.2456 11.4628C10.5894 11.8066 11.0558 11.9998 11.542 11.9998C12.0282 11.9998 12.4945 11.8066 12.8384 11.4628C13.1822 11.119 13.3753 10.6527 13.3753 10.1665C13.3753 9.68023 13.1822 9.21391 12.8384 8.8701C12.4945 8.52628 12.0282 8.33313 11.542 8.33313C11.0558 8.33313 10.5894 8.52628 10.2456 8.8701C9.90181 9.21391 9.70866 9.68023 9.70866 10.1665ZM16.8587 18.2487L14.8677 19.2919C14.8086 19.3226 14.7421 19.3364 14.6757 19.3315C14.6092 19.3267 14.5455 19.3035 14.4915 19.2645C14.4374 19.2255 14.3953 19.1723 14.3698 19.1107C14.3443 19.0492 14.3364 18.9818 14.347 18.916L14.7274 16.706L13.1168 15.1412C13.0688 15.0947 13.0347 15.0357 13.0186 14.9708C13.0025 14.9059 13.0049 14.8378 13.0257 14.7742C13.0464 14.7107 13.0846 14.6542 13.1359 14.6113C13.1872 14.5684 13.2495 14.5408 13.3157 14.5316L15.5414 14.209L16.5369 12.1987C16.5667 12.1388 16.6126 12.0885 16.6694 12.0532C16.7263 12.018 16.7918 11.9994 16.8587 11.9994C16.9255 11.9994 16.9911 12.018 17.0479 12.0532C17.1047 12.0885 17.1506 12.1388 17.1804 12.1987L18.1759 14.209L20.4016 14.5316C20.4676 14.5411 20.5297 14.5689 20.5807 14.6118C20.6318 14.6548 20.6698 14.7112 20.6905 14.7746C20.7112 14.838 20.7138 14.906 20.6979 14.9707C20.6819 15.0355 20.6482 15.0946 20.6005 15.1412L18.9899 16.706L19.3694 18.9151C19.3808 18.981 19.3735 19.0488 19.3483 19.1107C19.3231 19.1726 19.2811 19.2262 19.227 19.2655C19.1728 19.3047 19.1088 19.328 19.0421 19.3327C18.9754 19.3373 18.9087 19.3232 18.8497 19.2919L16.8587 18.2487Z" stroke="white" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto tab_world =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M12 20.25C16.5563 20.25 20.25 16.5563 20.25 12C20.25 7.44365 16.5563 3.75 12 3.75C7.44365 3.75 3.75 7.44365 3.75 12C3.75 16.5563 7.44365 20.25 12 20.25Z" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/><path d="M4.25 12H19.75M12 3.75C14.1 6.1 15.15 8.85 15.15 12C15.15 15.15 14.1 17.9 12 20.25M12 3.75C9.9 6.1 8.85 8.85 8.85 12C8.85 15.15 9.9 17.9 12 20.25" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto tab_skins =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M4.75 5.25H11L19.25 13.5L13.5 19.25L5.25 11V5.75C5.25 5.47386 5.02614 5.25 4.75 5.25Z" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/><circle cx="8.25" cy="8.25" r="1" stroke="white" stroke-width="1.5"/><path d="M17 3.75V7.25M15.25 5.5H18.75" stroke="white" stroke-width="1.6" stroke-linecap="round"/></svg>)";
		constexpr auto tab_misc =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M5 7H10M14 7H19M5 12H7M11 12H19M5 17H13M17 17H19M10 5.25V8.75M11 10.25V13.75M17 15.25V18.75" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto tab_config =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M4.25 7.25C4.25 6.42157 4.92157 5.75 5.75 5.75H9L11 7.75H18.25C19.0784 7.75 19.75 8.42157 19.75 9.25V17.25C19.75 18.0784 19.0784 18.75 18.25 18.75H5.75C4.92157 18.75 4.25 18.0784 4.25 17.25V7.25Z" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/><path d="M8 12.25H16M8 15.25H13" stroke="white" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"/></svg>)";

		constexpr auto cfg_folder_black =
			R"(<svg width="15" height="13" viewBox="0 0 15 13" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M2.25 0.75H5.25L7.5 3H12.75C13.1478 3 13.5294 3.15804 13.8107 3.43934C14.092 3.72064 14.25 4.10218 14.25 4.5V10.5C14.25 10.8978 14.092 11.2794 13.8107 11.5607C13.5294 11.842 13.1478 12 12.75 12H2.25C1.85218 12 1.47064 11.842 1.18934 11.5607C0.908035 11.2794 0.75 10.8978 0.75 10.5V2.25C0.75 1.85218 0.908035 1.47064 1.18934 1.18934C1.47064 0.908035 1.85218 0.75 2.25 0.75Z" stroke="#111111" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto cfg_folder_dim =
			R"(<svg width="15" height="13" viewBox="0 0 15 13" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M2.25 0.75H5.25L7.5 3H12.75C13.1478 3 13.5294 3.15804 13.8107 3.43934C14.092 3.72064 14.25 4.10218 14.25 4.5V10.5C14.25 10.8978 14.092 11.2794 13.8107 11.5607C13.5294 11.842 13.1478 12 12.75 12H2.25C1.85218 12 1.47064 11.842 1.18934 11.5607C0.908035 11.2794 0.75 10.8978 0.75 10.5V2.25C0.75 1.85218 0.908035 1.47064 1.18934 1.18934C1.47064 0.908035 1.85218 0.75 2.25 0.75Z" stroke="#ADC0FF" stroke-opacity="0.32" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto cfg_cloud_black =
			R"(<svg width="17" height="12" viewBox="0 0 17 12" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M4.24275 10.4998C2.31375 10.4998 0.75 8.99454 0.75 7.13754C0.75 5.28129 2.31375 3.77604 4.24275 3.77604C4.5375 2.45454 5.58825 1.37604 6.999 0.946291C8.409 0.517291 9.966 0.801541 11.082 1.69629C12.198 2.58879 12.7035 3.95154 12.4095 5.27304H13.152C14.5867 5.27304 15.75 6.44304 15.75 7.88754C15.75 9.33279 14.5867 10.5028 13.1512 10.5028H4.24275" stroke="#111111" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto cfg_cloud_dim =
			R"(<svg width="17" height="12" viewBox="0 0 17 12" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M4.24275 10.4998C2.31375 10.4998 0.75 8.99454 0.75 7.13754C0.75 5.28129 2.31375 3.77604 4.24275 3.77604C4.5375 2.45454 5.58825 1.37604 6.999 0.946291C8.409 0.517291 9.966 0.801541 11.082 1.69629C12.198 2.58879 12.7035 3.95154 12.4095 5.27304H13.152C14.5867 5.27304 15.75 6.44304 15.75 7.88754C15.75 9.33279 14.5867 10.5028 13.1512 10.5028H4.24275" stroke="#ADC0FF" stroke-opacity="0.32" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
		constexpr auto cfg_plus =
			R"(<svg width="16" height="15" viewBox="0 0 16 15" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M8 4V11M4 7.5H12" stroke="#ADC0FF" stroke-width="1.5" stroke-linecap="round"/></svg>)";

		constexpr auto intro_splash_logo =
			R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 4421.68 3676.26" width="4421.68" height="3676.26"><path fill="#FFFFFF" d="M38.84,2765.23L1886.62,168.91c160.29-225.22,494.79-225.22,655.08,0l1841.11,2586.94c97.92,137.59-.45,328.33-169.32,328.33h-404.81c-103.92,0-197.3-63.46-235.56-160.09l-547.58-1383.07c-29.67-74.94-102.1-124.17-182.71-124.17h0c-35.51,0-61.24,33.84-51.76,68.05l534.27,1928.03c36.69,132.4-62.89,263.32-200.28,263.32h-363.96c-79.77,0-147.65-58.14-159.9-136.97l-326.6-2314.95c-8.53-54.86-102.84-53.9-113.56.58l-438.38,2320.78c-14.94,75.86-81.45,130.56-158.77,130.56h-363.14c-141.3,0-241.4-137.96-197.57-272.29l616.11-1888.27c14.81-45.4-19.02-92.04-66.78-92.04h-13.3c-77.84,0-148.35,45.95-179.78,117.17l-621.67,1408.75c-41.4,93.82-135.29,153.43-237.81,150.99l-296.71-7.06c-166.58-3.97-260.99-192.52-164.38-328.27Z"/></svg>)";

	} // namespace svgs

	void menu::initialize_graphics( )
	{
		if ( this->m_intro_base_graphics_ready )
		{
			return;
		}

		constexpr auto icon_target{ 16.0f };
		this->m_textures.logo.resource = xdraw::load_svg( svgs::logo, icon_target * 2.0f / 14.0f, &this->m_textures.logo.width,
																		  &this->m_textures.logo.height, true );

		constexpr float k_intro_logo_view_w{ 4421.68f };
		constexpr float k_intro_logo_px_w{ 240.0f };
		this->m_textures.intro_splash.resource =
			xdraw::load_svg( svgs::intro_splash_logo, k_intro_logo_px_w / k_intro_logo_view_w,
							 &this->m_textures.intro_splash.width, &this->m_textures.intro_splash.height );
		this->m_textures.search.resource = xdraw::load_svg(
			svgs::search, icon_target / 16.0f, &this->m_textures.search.width, &this->m_textures.search.height );
		this->m_textures.settings.resource = xdraw::load_svg(
			svgs::settings, icon_target / 14.0f, &this->m_textures.settings.width, &this->m_textures.settings.height );

		constexpr float k_cfg_icon_scale{ 1.0f };
		this->m_textures.cfg_folder_on.resource =
			xdraw::load_svg( svgs::cfg_folder_black, k_cfg_icon_scale, &this->m_textures.cfg_folder_on.width,
							 &this->m_textures.cfg_folder_on.height );
		this->m_textures.cfg_folder_off.resource =
			xdraw::load_svg( svgs::cfg_folder_dim, k_cfg_icon_scale, &this->m_textures.cfg_folder_off.width,
							 &this->m_textures.cfg_folder_off.height );
		this->m_textures.cfg_cloud_on.resource =
			xdraw::load_svg( svgs::cfg_cloud_black, k_cfg_icon_scale, &this->m_textures.cfg_cloud_on.width,
							 &this->m_textures.cfg_cloud_on.height );
		this->m_textures.cfg_cloud_off.resource =
			xdraw::load_svg( svgs::cfg_cloud_dim, k_cfg_icon_scale, &this->m_textures.cfg_cloud_off.width,
							 &this->m_textures.cfg_cloud_off.height );
		this->m_textures.cfg_plus.resource = xdraw::load_svg( svgs::cfg_plus, 1.0f, &this->m_textures.cfg_plus.width,
															  &this->m_textures.cfg_plus.height );

		constexpr auto tab_target{ 21.0f };
		constexpr std::array<const char*, 7> tab_svgs{ svgs::tab_rage,	svgs::tab_legit, svgs::tab_player,
													   svgs::tab_world, svgs::tab_skins, svgs::tab_misc,
													   svgs::tab_config };
		for ( auto i = 0; i < 7; ++i )
		{
			this->m_textures.tabs[ i ].resource =
				xdraw::load_svg( tab_svgs[ i ], tab_target * 2.0f / 24.0f, &this->m_textures.tabs[ i ].width,
								 &this->m_textures.tabs[ i ].height, true );
		}

		this->m_intro_base_graphics_ready = true;
	}

	void menu::rebuild_search_index( )
	{
		this->m_search_entries.clear( );

		const auto all_settings = xui::binds::all( );
		this->m_search_entries.reserve( all_settings.size( ) );

		for ( const auto* setting : all_settings )
		{
			if ( !setting || setting->name.empty( ) )
			{
				continue;
			}

			search_entry entry{ };
			entry.name = setting->name;
			if ( setting->category.starts_with( "legitbot - " ) )
			{
				if ( setting->name == "standalone rcs" ) entry.name = "rcs";
				else if ( setting->name == "independent rcs" ) entry.name = "standalone rcs";
			}
			entry.category = setting->category;
			entry.name_lower = detail::to_lower_copy( entry.name );
			entry.category_lower = detail::to_lower_copy( entry.category );
			std::tie( entry.tab, entry.subtab ) = detail::map_category_to_tab( entry.category_lower );

			const auto& viewmodel = settings::g_esp.m_viewmodel;
			const auto in_chams = [ setting ]( const settings::esp::chams_config& chams ) {
				return setting == &chams.enabled || setting == &chams.primary.enabled ||
					   setting == &chams.secondary.enabled || setting == &chams.overlay.enabled;
			};
			if ( in_chams( viewmodel.weapon ) || in_chams( viewmodel.arms ) )
			{
				entry.tab = 2;
				entry.subtab = 2;
			}
			entry.bind_key = setting->bind.key;

			this->m_search_entries.emplace_back( std::move( entry ) );
		}
	}

	void menu::close_search( )
	{
		this->m_search_open = false;
		xui::ctx( ).active_text_input = xui::null_id;
		this->m_search_query.clear( );
		this->m_search_visible_indices.clear( );
	}

	void menu::activate_search_result( const std::size_t index )
	{
		if ( index >= this->m_search_visible_indices.size( ) )
		{
			return;
		}

		const auto& chosen = this->m_search_entries[ this->m_search_visible_indices[ index ] ];
		this->m_saved_subtabs[ this->m_tab ] = this->m_subtab;
		this->m_tab = std::clamp( chosen.tab, 0, 6 );
		this->m_subtab = std::clamp( chosen.subtab, 0, k_subtab_defs[ this->m_tab ].count - 1 );
		this->m_saved_subtabs[ this->m_tab ] = this->m_subtab;
		xui::set_highlight_target( chosen.name, 1.2f );
		this->close_search( );
	}

	void menu::draw_search_results( float x, float y, float w, float h )
	{
		xui::layout::set_cursor( x - this->m_x, y - this->m_y );
		this->m_search_visible_indices.clear( );

		auto query_lower = detail::to_lower_copy( this->m_search_query );
		for ( std::size_t i = 0; i < this->m_search_entries.size( ); ++i )
		{
			const auto& it = this->m_search_entries[ i ];
			if ( query_lower.empty( ) || it.name_lower.find( query_lower ) != std::string::npos ||
				 it.category_lower.find( query_lower ) != std::string::npos )
			{
				this->m_search_visible_indices.emplace_back( i );
				if ( this->m_search_visible_indices.size( ) >= 50 )
				{
					break;
				}
			}
		}

		if ( xui::begin_child( "##menu_search_results", w, h, true ) )
		{
			for ( std::size_t i = 0; i < this->m_search_visible_indices.size( ); ++i )
			{
				const auto& item = this->m_search_entries[ this->m_search_visible_indices[ i ] ];

				const auto avail_w = xui::layout::avail( ).first;
				const auto row_h = 44.0f;
				const auto row = xui::layout::item( avail_w, row_h );
				const auto hovered = xui::ctx( ).input.in_rect( row );
				const auto row_anim = xui::anim::lerp( xui::fnv1a( "search_row" ) + static_cast<std::uintptr_t>( i ),
													   hovered ? 1.0f : 0.0f, 12.0f );

				auto& dl = xui::draw::current( );
				const auto row_bg = xui::lerp( tokens::col_card, tokens::col_accent.alpha( 90 ), row_anim * 0.35f );
				dl.rect_filled( row.x, row.y, row.w, row.h, row_bg, xdraw::corner_radius{ 8.0f } );

				const auto label_col = xui::lerp( tokens::col_text, tokens::col_dark, row_anim * 0.2f );
				const auto sub_col = tokens::col_text_dim;
				const auto name_th = xdraw::measure_text( item.name ).second;
				const auto subtitle = item.category.empty( ) ? "misc" : item.category.c_str( );
				const auto sub_th = xdraw::measure_text( subtitle ).second;
				const auto block_h = name_th + 3.0f + sub_th;
				const auto text_start_y = row.y + ( row.h - block_h ) * 0.5f;
				const auto name_y = text_start_y;
				dl.text( row.x + 8.0f, name_y, item.name, label_col );

				const auto sub_y = name_y + name_th + 3.0f;
				dl.text( row.x + 8.0f, sub_y, subtitle, sub_col.alpha( 170 ) );

				if ( item.bind_key != 0 )
				{
					const auto key = xui::key_name( item.bind_key );
					const auto [ kw, kh ] = xdraw::measure_text( key );
					const auto bh = 20.0f;
					const auto bw = kw + 16.0f;
					const auto bx = row.right( ) - bw - 6.0f;
					const auto by = row.y + ( row.h - bh ) * 0.5f;
					dl.rect_filled( bx, by, bw, bh, tokens::col_card, xdraw::corner_radius{ 5.0f } );
					dl.text( bx + 8.0f, by + ( bh - kh ) * 0.5f, key, tokens::col_text_dim );
				}

				if ( hovered && xui::ctx( ).input.mouse_clicked && !xui::ctx( ).overlay_blocking( ) )
				{
					this->activate_search_result( i );
					break;
				}
			}

			xui::end_child( );
		}

		if ( !this->m_search_visible_indices.empty( ) )
		{
			for ( const auto key : xui::ctx( ).input.key_presses( ) )
			{
				if ( key == SDL_SCANCODE_RETURN )
				{
					this->activate_search_result( 0 );
					break;
				}
			}
		}
	}

	bool menu::draw_intro( )
	{
		if ( this->m_intro_finished )
		{
			return false;
		}
		const auto dt = std::clamp( xdraw::delta_time( ), 0.0f, 0.05f );
		this->m_intro_elapsed += dt;
		constexpr float total_duration = 2.95f;
		if ( this->m_intro_elapsed >= total_duration )
		{
			this->m_intro_finished = true;
			return false;
		}

		const auto [ sw, sh ] = xdraw::viewport_size( );
		if ( sw < 64.0f || sh < 64.0f )
		{
			return true;
		}

		const float t = this->m_intro_elapsed;
		const float bg_in = xui::ease::out_cubic( std::clamp( t / 0.45f, 0.0f, 1.0f ) );
		const float bg_out = t > 2.25f ? 1.0f - xui::ease::out_cubic( std::clamp( ( t - 2.25f ) / 0.70f, 0.0f, 1.0f ) ) : 1.0f;
		const float master_a = bg_in * bg_out;

		auto& dl = xdraw::get( xdraw::layer::top );
		auto& glow = xdraw::get_glow( xdraw::layer::top );

		// Fullscreen Fatality-style cinematic blur + dark tint scrim (no boxy card)
		if ( master_a > 0.04f )
		{
			dl.rect_filled_blurred( 0.0f, 0.0f, sw, sh, xdraw::corner_radius{ 0.0f } );
			dl.rect_filled( 0.0f, 0.0f, sw, sh,
							xdraw::color{ 7, 6, 12, static_cast<std::uint8_t>( 148.0f * master_a ) } );
		}

		const float cx = sw * 0.5f;
		const float cy = sh * 0.5f;
		const auto accent = tokens::col_accent;

		// Measure each glyph of "ELOCITY" + inverted Velocity logo as the leading "V"
		xdraw::push_font( rendering::g_fonts.inter_bold[ rendering::fonts::size::big ] );
		const auto [ ref_w, ref_h ] = xdraw::measure_text( "E" );
		const float glyph_h = std::max( 28.0f, ref_h );
		const float tracking = 6.0f;
		const bool has_logo = this->m_textures.intro_splash.resource && this->m_textures.intro_splash.width > 0;
		const float logo_h = glyph_h * 0.92f;
		const float logo_w = has_logo
								 ? logo_h * ( static_cast<float>( this->m_textures.intro_splash.width ) /
											  static_cast<float>( this->m_textures.intro_splash.height ) )
								 : ref_w;

		constexpr std::array<const char*, 7> rest_letters{ "E", "L", "O", "C", "I", "T", "Y" };
		std::array<float, 7> letter_w{ };
		float total_w = logo_w + tracking;
		for ( std::size_t i = 0; i < rest_letters.size( ); ++i )
		{
			letter_w[ i ] = xdraw::measure_text( rest_letters[ i ] ).first;
			total_w += letter_w[ i ] + ( i + 1 < rest_letters.size( ) ? tracking : 0.0f );
		}

		float cursor_x = std::floor( cx - total_w * 0.5f );
		const float base_y = std::floor( cy - glyph_h * 0.5f );

		// Helper for per-letter smooth Fatality-style purple/accent gradient + staggered slide-up
		auto letter_color = [ & ]( float frac, std::uint8_t a ) -> xdraw::color {
			const float r = std::clamp( accent.r * ( 0.88f + 0.25f * frac ) + 18.0f * frac, 0.0f, 255.0f );
			const float g = std::clamp( accent.g * ( 0.85f + 0.10f * ( 1.0f - frac ) ), 0.0f, 255.0f );
			const float b = std::clamp( accent.b * ( 1.05f - 0.05f * frac ) + 15.0f, 0.0f, 255.0f );
			return xdraw::color{ static_cast<std::uint8_t>( r ), static_cast<std::uint8_t>( g ),
								 static_cast<std::uint8_t>( b ), a };
		};

		// Leading "V" — upside-down Velocity logo (uv: (0,1) -> (1,0))
		{
			const float p = xui::ease::out_cubic( std::clamp( ( t - 0.14f ) / 0.42f, 0.0f, 1.0f ) );
			const float a_f = p * bg_out;
			const float y_off = ( 1.0f - p ) * 22.0f;
			const auto fg_a = static_cast<std::uint8_t>( 255.0f * a_f );
			const auto gl_a = static_cast<std::uint8_t>( 165.0f * a_f );
			const float lx = cursor_x;
			const float ly = base_y + ( glyph_h - logo_h ) * 0.5f + y_off;
			if ( fg_a > 2 )
			{
				if ( has_logo )
				{
					glow.image_uv( lx, ly, logo_w, logo_h, this->m_textures.intro_splash.resource.get( ),
								   0.0f, 1.0f, 1.0f, 0.0f, letter_color( 0.0f, gl_a ) );
					dl.image_uv( lx, ly, logo_w, logo_h, this->m_textures.intro_splash.resource.get( ),
								 0.0f, 1.0f, 1.0f, 0.0f, letter_color( 0.0f, fg_a ) );
				}
				else
				{
					glow.text( lx, base_y + y_off, "V", letter_color( 0.0f, gl_a ) );
					dl.text( lx, base_y + y_off, "V", letter_color( 0.0f, fg_a ) );
				}
			}
			cursor_x += logo_w + tracking;
		}

		// Staggered reveal for "E L O C I T Y"
		for ( std::size_t i = 0; i < rest_letters.size( ); ++i )
		{
			const float delay = 0.22f + static_cast<float>( i ) * 0.065f;
			const float p = xui::ease::out_cubic( std::clamp( ( t - delay ) / 0.38f, 0.0f, 1.0f ) );
			const float a_f = p * bg_out;
			const float y_off = ( 1.0f - p ) * 22.0f;
			const float frac = static_cast<float>( i + 1 ) / 7.0f;
			const auto fg_a = static_cast<std::uint8_t>( 255.0f * a_f );
			const auto gl_a = static_cast<std::uint8_t>( 155.0f * a_f );
			if ( fg_a > 2 )
			{
				const float gx = std::floor( cursor_x );
				const float gy = std::floor( base_y + y_off );
				glow.text( gx, gy, rest_letters[ i ], letter_color( frac, gl_a ) );
				dl.text( gx, gy, rest_letters[ i ], letter_color( frac, fg_a ) );
			}
			cursor_x += letter_w[ i ] + tracking;
		}
		xdraw::pop_font( );

		return true;
	}

	void menu::draw( )
	{
		if ( this->m_theme_preset != std::clamp( settings::g_misc.menu_theme.value, 0, 2 ) )
			this->apply_theme_preset( settings::g_misc.menu_theme.value );
		if ( this->draw_intro( ) )
		{
			return;
		}
		xui::begin( );
		this->sync_theme_style( );
		{
			const auto dt = xdraw::delta_time( );
			const auto anim_speed = this->m_open ? 10.5f : 14.0f;
			const auto anim_target = this->m_open ? 1.0f : 0.0f;
			this->m_open_anim += ( anim_target - this->m_open_anim ) * std::min( anim_speed * dt, 1.0f );

			if ( this->m_open_anim < 0.01f && !this->m_open )
			{
				xui::end( );
				return;
			}

			const auto [ vp_w, vp_h ] = xdraw::viewport_size( );
			if ( vp_w > 100.0f && vp_h > 100.0f )
			{
				const float max_x = std::max( 8.0f, vp_w - this->m_w - 8.0f );
				const float max_y = std::max( 8.0f, vp_h - this->m_h - 8.0f );
				this->m_x = std::clamp( this->m_x, 8.0f, max_x );
				this->m_y = std::clamp( this->m_y, 8.0f, max_y );
			}

			const auto eased = this->m_open ? xui::ease::out_cubic( this->m_open_anim )
											: ( this->m_open_anim * this->m_open_anim );
			// Optional fullscreen blurred backdrop behind open menu
			if ( settings::g_misc.menu_backdrop_blur.value && eased > 0.03f && vp_w > 100.0f && vp_h > 100.0f )
			{
				auto& bg_dl = xdraw::get( xdraw::layer::middle );
				bg_dl.rect_filled_blurred( 0.0f, 0.0f, vp_w, vp_h, xdraw::corner_radius{ 0.0f } );
				bg_dl.rect_filled( 0.0f, 0.0f, vp_w, vp_h,
								   xdraw::color{ 5, 6, 10, static_cast<std::uint8_t>( 95.0f * eased ) } );
			}
			// Fullscreen parallax atmospheric snowfall behind the open menu
			if ( ( this->m_theme_preset == 1 || settings::g_misc.menu_snow.value ) && eased > 0.03f && vp_w > 100.0f &&
				 vp_h > 100.0f )
			{
				struct bg_flake {
					float x, y, speed, radius, phase, drift, depth;
				};
				static std::array<bg_flake, 76> bg_flakes{ };
				static bool bg_snow_init{ false };
				if ( !bg_snow_init )
				{
					std::uint32_t rng = 0x71c3a9u;
					const auto next_f = [&]() {
						rng = rng * 1664525u + 1013904223u;
						return static_cast<float>( ( rng >> 8 ) & 0xffffu ) / 65535.0f;
					};
					for ( auto& f : bg_flakes )
					{
						f.x = next_f( );
						f.y = next_f( );
						f.depth = next_f( ); // 0 = far, 1 = near
						f.speed = 0.025f + f.depth * 0.075f;
						f.radius = 1.0f + f.depth * 2.6f;
						f.phase = next_f( ) * 6.283185f;
						f.drift = 0.006f + f.depth * 0.018f;
					}
					bg_snow_init = true;
				}
				static float bg_snow_t{ 0.0f };
				const float sdt = std::clamp( dt, 0.0f, 0.05f );
				bg_snow_t += sdt;

				auto& bg_dl = xdraw::get( xdraw::layer::middle );
				auto& bg_glow = xdraw::get_glow( xdraw::layer::middle );
				for ( auto& f : bg_flakes )
				{
					f.y += f.speed * sdt;
					f.x += 0.005f * ( 0.4f + f.depth ) * sdt;
					if ( f.y > 1.04f ) f.y = -0.04f;
					if ( f.x > 1.04f ) f.x = -0.04f;
					const float px = ( f.x + std::sin( bg_snow_t * ( 0.9f + f.depth * 0.8f ) + f.phase ) * f.drift ) * vp_w;
					const float py = f.y * vp_h;
					const auto a = static_cast<std::uint8_t>( ( 65.0f + f.depth * 145.0f ) * eased );
					if ( f.depth > 0.55f )
					{
						bg_glow.circle_filled( px, py, f.radius * 1.8f,
											   xdraw::color{ 190, 232, 255, static_cast<std::uint8_t>( a * 0.35f ) } );
					}
					bg_dl.circle_filled( px, py, f.radius, xdraw::color{ 235, 246, 255, a } );
				}
			}
			const auto slide_y = ( 1.0f - eased ) * 16.0f;
			float anim_y = this->m_y + slide_y;
			this->m_anim_y = anim_y;
			if ( !xui::begin_window( "##menu", this->m_x, anim_y, this->m_w, this->m_h, false, 200.0f, 200.0f, eased ) )
			{
				xui::end( );
				return;
			}
			this->m_anim_y = anim_y;
			if ( this->m_open_anim > 0.98f )
			{
				this->m_y = anim_y - slide_y;
			}

			xdraw::push_font( rendering::g_fonts.inter_bold[ rendering::fonts::size::normal ] );
			auto& dl = xui::draw::current( );
			const auto wx = this->m_x;
			const auto wy = anim_y;
			const auto ww = this->m_w;
			const auto wh = this->m_h;

			// Theme backdrop effects (clipped to menu bounds):
			// Theme 0: Obsidian Violet (ambient violet top wash + tactical dot grid)
			// Theme 1: Frost Glacier (arctic cyan sheen + falling snow + sculpted snowdrift cap)
			// Theme 2: Fatality Crimson (velvet crimson top wash + cyber stripes + breathing mascot)
			{
				dl.push_clip( wx, wy, ww, wh );
				const auto accent = tokens::col_accent;
				const auto accent_alt = this->m_theme_preset == 0   ? xdraw::color{ 105, 190, 255, 220 }
										: this->m_theme_preset == 1 ? xdraw::color{ 195, 240, 255, 230 }
																	: xdraw::color{ 255, 110, 165, 225 };
				// Soft ambient top glow wash tinted by active theme
				dl.rect_filled_gradient( wx, wy, ww, 115.0f,
										 accent.alpha( 26 ), accent_alt.alpha( 18 ),
										 accent.alpha( 0 ), accent_alt.alpha( 0 ) );
				// Gradient top accent bar with soft neon bloom
				dl.rect_filled_gradient( wx + 1.0f, wy + 1.0f, ww - 2.0f, 2.5f,
										 accent.alpha( 235 ), accent_alt.alpha( 235 ),
										 accent.alpha( 190 ), accent_alt.alpha( 190 ) );
				xdraw::get_glow( ).rect_filled( wx + 10.0f, wy + 1.0f, ww - 20.0f, 3.0f, accent.alpha( 145 ) );

				if ( this->m_theme_preset == 0 )
				{
					// Subtle tactical dot-grid + bottom ambient glow across Obsidian Violet background
					dl.rect_filled_gradient( wx, wy + wh - 90.0f, ww, 90.0f,
											 accent.alpha( 0 ), accent_alt.alpha( 0 ),
											 accent_alt.alpha( 14 ), accent.alpha( 18 ) );
					const auto dot_col = accent.alpha( 18 );
					for ( float gy = wy + 18.0f; gy < wy + wh - 12.0f; gy += 22.0f )
					{
						for ( float gx = wx + 18.0f; gx < wx + ww - 12.0f; gx += 22.0f )
						{
							dl.rect_filled( gx, gy, 1.5f, 1.5f, dot_col );
						}
					}
				}
				else if ( this->m_theme_preset == 2 )
				{
					// Bottom-left diagonal crimson cyber stripes + warm bottom glow
					dl.rect_filled_gradient( wx, wy + wh - 95.0f, ww, 95.0f,
											 accent.alpha( 0 ), accent.alpha( 0 ),
											 accent.alpha( 22 ), accent.alpha( 10 ) );
					for ( int s_i = 0; s_i < 6; ++s_i )
					{
						const float sx = wx + 10.0f + s_i * 11.0f;
						const float sy = wy + wh - 34.0f;
						dl.line( sx, sy, sx + 12.0f, sy - 16.0f, accent.alpha( 42 ), 2.0f );
					}
					// Subtle breathing cyber-fox geometric mascot emblem in bottom-right corner.
					static float mascot_t{ 0.0f };
					mascot_t += std::clamp( dt, 0.0f, 0.05f );
					const float pulse = 0.72f + 0.28f * std::sin( mascot_t * 2.2f );
					const float mx = wx + ww - 84.0f;
					const float my = wy + wh - 76.0f;
					const auto line_col = accent.alpha( static_cast<std::uint8_t>( 78.0f * pulse ) );
					const auto glow_col = accent.alpha( static_cast<std::uint8_t>( 48.0f * pulse ) );
					const float head_poly[]{
						mx - 34.0f, my - 30.0f,
						mx - 14.0f, my - 10.0f,
						mx + 14.0f, my - 10.0f,
						mx + 34.0f, my - 30.0f,
						mx + 30.0f, my + 8.0f,
						mx,         my + 34.0f,
						mx - 30.0f, my + 8.0f
					};
					xdraw::get_glow( ).polyline( head_poly, glow_col, true, 3.0f );
					dl.polyline( head_poly, line_col, true, 1.5f );
					const auto eye_col = accent.alpha( static_cast<std::uint8_t>( 185.0f * pulse ) );
					dl.line( mx - 16.0f, my + 2.0f, mx - 6.0f, my + 6.0f, eye_col, 2.0f );
					dl.line( mx + 16.0f, my + 2.0f, mx + 6.0f, my + 6.0f, eye_col, 2.0f );
					xdraw::get_glow( ).line( mx - 16.0f, my + 2.0f, mx - 6.0f, my + 6.0f, eye_col, 3.0f );
					xdraw::get_glow( ).line( mx + 16.0f, my + 2.0f, mx + 6.0f, my + 6.0f, eye_col, 3.0f );
				}

				// Subtle frost sheen inside menu when Frost theme or menu snow is enabled
				if ( this->m_theme_preset == 1 || settings::g_misc.menu_snow.value )
				{
					dl.rect_filled_gradient( wx, wy, ww, 72.0f,
											 xdraw::color{ 185, 232, 255, 20 }, xdraw::color{ 185, 232, 255, 20 },
											 xdraw::color{ 185, 232, 255, 0 }, xdraw::color{ 185, 232, 255, 0 } );
				}
				dl.pop_clip( );

				// Smooth continuous sculpted snowdrift resting cleanly on top of the menu edge (drawn on top layer, unclipped)
				if ( ( this->m_theme_preset == 1 || settings::g_misc.menu_snow.value ) && eased > 0.05f )
				{
					auto& top_dl = xdraw::get( xdraw::layer::top );
					auto& top_glow = xdraw::get_glow( xdraw::layer::top );
					const auto a_crest = static_cast<std::uint8_t>( 242.0f * eased );
					const auto a_shade = static_cast<std::uint8_t>( 195.0f * eased );
					const auto a_glow = static_cast<std::uint8_t>( 42.0f * eased );

					const float x_start = wx + 3.0f;
					const float x_end = wx + ww - 3.0f;
					const float span = std::max( 1.0f, x_end - x_start );
					constexpr float step = 3.0f;

					const auto drift_height = []( float u ) -> float {
						const float edge_taper = std::sin( std::clamp( u, 0.0f, 1.0f ) * 3.14159265f );
						const float envelope = std::pow( std::max( 0.0f, edge_taper ), 0.45f );
						const float waves = 0.56f
											+ 0.24f * std::sin( u * 11.3f + 0.4f )
											+ 0.13f * std::cos( u * 23.7f - 0.8f )
											+ 0.07f * std::sin( u * 41.0f );
						return envelope * ( 3.2f + 7.2f * std::clamp( waves, 0.15f, 1.0f ) );
					};

					// Continuous organic snowdrift bank (no beads/circles, smooth curve)
					for ( float x = x_start; x < x_end; x += step )
					{
						const float u0 = ( x - x_start ) / span;
						const float u1 = std::min( 1.0f, ( x + step - x_start ) / span );
						const float h0 = drift_height( u0 );
						const float h1 = drift_height( u1 );
						const float h_avg = 0.5f * ( h0 + h1 );
						if ( h_avg < 0.6f ) continue;

						const float x1 = std::min( x + step + 0.5f, x_end );
						// Soft bottom icy shadow lip hugging the menu border
						const float base_quad[ 8 ]{
							x,  wy - h0,
							x1, wy - h1,
							x1, wy + 2.2f,
							x,  wy + 2.2f
						};
						top_dl.convex_filled( base_quad, xdraw::color{ 195, 226, 252, a_shade } );

						// Bright snow crest on top
						const float crest_quad[ 8 ]{
							x,  wy - h0,
							x1, wy - h1,
							x1, wy + 0.6f,
							x,  wy + 0.6f
						};
						top_dl.convex_filled( crest_quad, xdraw::color{ 246, 251, 255, a_crest } );
					}

					// Soft icy rim glow along the top crest
					top_glow.line( x_start + 12.0f, wy - 3.5f, x_end - 12.0f, wy - 3.5f,
								   xdraw::color{ 185, 228, 255, a_glow }, 5.0f );

					// Delicate tapered snow overhangs / mini-icicles at natural drift peaks
					static constexpr float k_icicles[][ 2 ]{
						{ 0.09f, 7.0f }, { 0.23f, 5.5f }, { 0.41f, 8.5f },
						{ 0.58f, 6.0f }, { 0.76f, 9.0f }, { 0.91f, 6.5f }
					};
					for ( const auto& ic : k_icicles )
					{
						const float ix = x_start + ic[ 0 ] * span;
						const float ilen = ic[ 1 ];
						const float iw = 2.6f;
						const float tri[ 6 ]{
							ix - iw, wy + 1.5f,
							ix + iw, wy + 1.5f,
							ix,      wy + 1.5f + ilen
						};
						top_dl.convex_filled( tri, xdraw::color{ 215, 240, 255, static_cast<std::uint8_t>( 175.0f * eased ) } );
					}
				}
			}

			const auto nav_x = wx + tokens::gap;
			const auto nav_y = wy + tokens::gap;
			const auto nav_w = ww - tokens::gap * 2.0f;
			const auto nav_h = tokens::subtab_bar_h;

			dl.rect_filled( nav_x, nav_y, nav_w, nav_h, tokens::col_card,
							xdraw::corner_radius{ tokens::card_rounding } );

			this->draw_side_bar( nav_w );

			const auto content_x = nav_x;
			const auto content_y = nav_y + nav_h + tokens::gap;
			const auto content_w = nav_w;
			const auto content_h = wh - tokens::gap * 2.0f - nav_h - tokens::gap;

			this->draw_top_bar( content_w );

			const auto body_y = content_y + tokens::subtab_bar_h + tokens::gap;
			const auto body_h = content_h - tokens::subtab_bar_h - tokens::gap;
			const auto col_w = ( content_w - tokens::gap ) * 0.5f;

			xdraw::get_glow( ).rect( wx, wy, ww, wh, tokens::col_accent.alpha( 65 ),
									 xdraw::corner_radius{ 4.0f }, 1.5f );
			dl.rect( wx, wy, ww, wh, tokens::col_accent.alpha( 75 ),
					 xdraw::corner_radius{ 4.0f }, 1.0f );

			this->m_body_x = content_x;
			this->m_body_y = body_y;
			this->m_body_w = content_w;
			this->m_body_h = body_h;
			xui::layout::set_cursor( content_x - wx, body_y - wy );

			if ( this->m_search_open )
			{

				xui::ctx( ).inside_overlay = xui::fnv1a( "menu_search_mode" );
				this->draw_search_results( content_x, body_y, content_w, body_h );
				xui::ctx( ).inside_overlay = xui::null_id;

				xui::end_window( );
				xui::end( );
				xdraw::pop_font( );
				return;
			}

			if ( this->m_tab != 4 )
			{
				features::changer::g_panorama_preview.close( );
			}
			switch ( this->m_tab )
			{
			case 0:
				this->draw_ragebot( col_w );
				break;
			case 1:
				this->draw_legitbot( col_w );
				break;
			case 2:
				this->draw_player( col_w );
				break;
			case 3:
				this->draw_world( col_w );
				break;
			case 4:
				this->draw_skins( col_w );
				break;
			case 5:
				this->draw_misc( col_w );
				break;
			case 6:
				this->draw_config( col_w );
				break;
			}

			xui::end_window( );
			xdraw::pop_font( );
		}
		xui::end( );
	}

	void menu::draw_side_bar( float w )
	{
		auto& dl = xui::draw::current( );
		const auto& input = xui::ctx( ).input;

		const auto nav_x = this->m_x + tokens::gap;
		const auto nav_y = this->m_anim_y + tokens::gap;
		const auto nav_h = tokens::subtab_bar_h;
		const auto pad{ 4.0f };
		const auto item_h = nav_h - pad * 2.0f;

		constexpr auto skew{ 7.0f };

		// Left logo parallelogram
		{
			const auto pill_x = nav_x + pad;
			const auto pill_y = nav_y + pad;
			const auto pill_w = item_h + 14.0f;
			detail::draw_parallelogram( dl, pill_x, pill_y, pill_w, item_h, skew, tokens::col_accent );

			const auto lw = static_cast<float>( this->m_textures.logo.width ) * .5f;
			const auto lh = static_cast<float>( this->m_textures.logo.height ) * .5f;
			dl.image( pill_x + ( pill_w - lw ) * 0.5f, pill_y + ( item_h - lh ) * 0.5f, lw, lh,
					  this->m_textures.logo.resource.get( ) );
		}

		// Horizontal parallelogram main tabs
		constexpr auto tab_count{ 7 };
		static constexpr const char* tab_labels[ tab_count ]{ "rage", "legit", "player", "world", "skins", "misc", "config" };
		const auto tabs_start_x = nav_x + pad + ( item_h + 14.0f ) + 6.0f;
		const auto tab_gap{ 2.0f };
		auto cur_x = tabs_start_x;

		for ( auto i = 0; i < tab_count; ++i )
		{
			const auto [ tw, th ] = xdraw::measure_text( tab_labels[ i ] );
			const auto& tex = this->m_textures.tabs[ i ];
			const auto iw = static_cast<float>( tex.width ) * .42f;
			const auto ih = static_cast<float>( tex.height ) * .42f;
			const auto btn_w = std::floor( iw + tw + 28.0f );
			const auto btn = xui::rect{ cur_x, nav_y + pad, btn_w, item_h };
			cur_x += btn_w - skew + tab_gap + 4.0f;

			const auto hovered = input.in_rect( btn );
			const auto is_active = ( this->m_tab == i );

			if ( !this->m_search_open && hovered && input.mouse_clicked && !xui::ctx( ).overlay_blocking( ) )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				this->m_saved_subtabs[ this->m_tab ] = this->m_subtab;
				this->m_tab = i;
				this->m_subtab = std::clamp( this->m_saved_subtabs[ i ], 0, k_subtab_defs[ i ].count - 1 );
			}

			const auto hover_anim = xui::anim::lerp( xui::fnv1a( "sidebar" ) + i, hovered ? 1.0f : 0.0f, 12.0f );
			const auto active_anim =
				xui::anim::lerp( xui::fnv1a( "sidebar_active" ) + i, is_active ? 1.0f : 0.0f, 10.0f );

			if ( active_anim > 0.01f )
			{
				const auto fill_a = static_cast<std::uint8_t>( 32.0f * active_anim );
				const auto border_a = static_cast<std::uint8_t>( 140.0f * active_anim );
				detail::draw_parallelogram( dl, btn.x, btn.y, btn.w, btn.h, skew,
											tokens::col_accent.alpha( fill_a ),
											tokens::col_accent.alpha( border_a ), 1.0f );
				const auto line_a = static_cast<std::uint8_t>( 255.0f * active_anim );
				dl.line( btn.x + 2.0f, btn.y + btn.h - 1.0f, btn.x + btn.w - skew - 2.0f, btn.y + btn.h - 1.0f,
						 tokens::col_accent.alpha( line_a ), 2.0f );
				xdraw::get_glow( ).line( btn.x + 2.0f, btn.y + btn.h - 1.0f, btn.x + btn.w - skew - 2.0f, btn.y + btn.h - 1.0f,
										 tokens::col_accent.alpha( static_cast<std::uint8_t>( 160.0f * active_anim ) ), 3.0f );
			}
			else if ( hover_anim > 0.01f )
			{
				detail::draw_parallelogram( dl, btn.x, btn.y, btn.w, btn.h, skew,
											tokens::col_elevated.alpha( static_cast<std::uint8_t>( 95.0f * hover_anim ) ),
											tokens::col_accent.alpha( static_cast<std::uint8_t>( 55.0f * hover_anim ) ), 1.0f );
			}

			auto fg_col = xui::lerp( tokens::col_text_dim.alpha( 170 ), tokens::col_text, hover_anim * 0.75f );
			if ( is_active )
			{
				fg_col = xui::lerp( fg_col, tokens::col_text, active_anim );
			}

			const auto icon_x = btn.x + skew * 0.5f + 8.0f;
			const auto icon_y = btn.y + ( btn.h - ih ) * 0.5f;
			dl.image( icon_x, icon_y, iw, ih, tex.resource.get( ), fg_col );
			dl.text( std::floor( icon_x + iw + 6.0f ), std::floor( btn.y + ( btn.h - th ) * 0.5f ), tab_labels[ i ], fg_col );
		}

		// Right-aligned avatar & horizontal theme swatches
		const auto avatar_size = item_h;
		const auto avatar_x = nav_x + w - pad - avatar_size;
		const auto avatar_y = nav_y + pad;

		if ( avatar_x - cur_x >= 68.0f )
		{
			this->draw_theme_swatches( avatar_x, nav_y + nav_h * 0.5f );
		}

		this->try_load_user_avatar( );
		if ( const auto& avatar = this->m_textures.user.resource )
		{
			dl.image( std::floor( avatar_x ), std::floor( avatar_y ), avatar_size, avatar_size, avatar.get( ),
					  xdraw::corner_radius{ 7.0f } );
		}
		else
		{
			const auto cx = avatar_x + avatar_size * 0.5f;
			dl.rect_filled( avatar_x, avatar_y, avatar_size, avatar_size, tokens::col_elevated,
							xdraw::corner_radius{ 7.0f } );
			dl.circle_filled( cx, avatar_y + avatar_size * 0.34f, avatar_size * 0.11f, tokens::col_text );
			dl.rect_filled( cx - avatar_size * 0.2f, avatar_y + avatar_size * 0.51f, avatar_size * 0.4f,
							avatar_size * 0.23f, tokens::col_text, xdraw::corner_radius{ avatar_size * 0.1f } );
		}
	}

	void menu::try_load_user_avatar( )
	{
		if ( this->m_textures.user.resource )
		{
			return;
		}

		this->m_user_avatar_retry_delay -= xdraw::delta_time( );
		if ( this->m_user_avatar_retry_delay > 0.0f )
		{
			return;
		}
		this->m_user_avatar_retry_delay = 1.0f;

		if ( !steam::user::initialize( ) || !steam::friends::initialize( ) || !steam::utils::initialize( ) )
		{
			return;
		}

		const auto steam_id = steam::user::get_steam_id( );
		if ( !steam_id )
		{
			return;
		}

		const auto image = steam::friends::get_medium_friend_avatar( steam_id );
		if ( image <= 0 )
		{
			return;
		}

		std::uint32_t width{ }, height{ };
		if ( !steam::utils::get_image_size( image, &width, &height ) || !width || !height || width > 1024 ||
			 height > 1024 )
		{
			return;
		}

		std::vector<std::uint8_t> rgba( width * height * 4 );
		if ( !steam::utils::get_image_rgba( image, rgba.data( ), static_cast<int>( rgba.size( ) ) ) )
		{
			return;
		}

		this->m_textures.user.resource =
			xdraw::create_srv_from_rgba( rgba.data( ), static_cast<int>( width ), static_cast<int>( height ) );
		this->m_textures.user.width = static_cast<int>( width );
		this->m_textures.user.height = static_cast<int>( height );
	}

	void menu::draw_theme_swatches( float right_x, float center_y )
	{
		if ( this->m_search_open )
		{
			return;
		}

		auto& dl = xui::draw::current( );
		const auto& input = xui::ctx( ).input;

		static constexpr xdraw::color k_preset_colors[ 3 ]{
			xdraw::color{ 160, 126, 255, 255 }, xdraw::color{ 130, 225, 255, 255 }, xdraw::color{ 255, 58, 108, 255 },
		};

		constexpr auto swatch_count{ 3 };
		constexpr auto dot_d{ 8.0f };
		constexpr auto dot_gap{ 6.0f };
		const auto block_w = swatch_count * dot_d + ( swatch_count - 1 ) * dot_gap;
		const auto swatch_x = right_x - block_w - 10.0f;

		for ( auto i = 0; i < swatch_count; ++i )
		{
			const auto dot_x = swatch_x + static_cast<float>( i ) * ( dot_d + dot_gap );
			const auto hit = xui::rect{ dot_x - 2.0f, center_y - dot_d * 0.5f - 3.0f, dot_d + 4.0f, dot_d + 6.0f };
			const auto hovered = input.in_rect( hit );
			const auto is_active = ( this->m_theme_preset == i );
			const auto hover_anim =
				xui::anim::lerp( xui::fnv1a( "theme_swatch" ) + i, ( hovered || is_active ) ? 1.0f : 0.0f, 14.0f );
			const auto radius = dot_d * 0.5f + hover_anim * 0.75f;
			const auto cx = dot_x + dot_d * 0.5f;

			if ( is_active )
			{
				dl.circle_filled( cx, center_y, radius + 1.5f, tokens::col_text.alpha( 200 ) );
			}

			dl.circle_filled( cx, center_y, radius, k_preset_colors[ i ] );

			if ( !xui::ctx( ).overlay_blocking( ) && !xui::ctx( ).widget_clicked && hovered && input.mouse_clicked )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				this->apply_theme_preset( i );
			}
		}
	}

	void menu::apply_theme_preset( int preset )
	{
		this->m_theme_preset = std::clamp( preset, 0, 2 );
		settings::g_misc.menu_theme.value = this->m_theme_preset;

		switch ( this->m_theme_preset )
		{
		default:
		case 0: // Obsidian Violet — Electric Violet + Midnight Indigo
			tokens::col_accent = xdraw::color{ 168, 128, 255, 255 };
			tokens::col_dark = xdraw::color{ 8, 8, 13, 255 };
			tokens::col_text = xdraw::color{ 242, 238, 255, 248 };
			tokens::col_text_dim = xdraw::color{ 176, 162, 228, 132 };
			tokens::col_card = xdraw::color{ 14, 13, 21, 226 };
			tokens::col_elevated = xdraw::color{ 23, 21, 34, 244 };
			break;
		case 1: // Frost Glacier — Arctic Ice Cyan
			tokens::col_accent = xdraw::color{ 118, 224, 255, 255 };
			tokens::col_dark = xdraw::color{ 6, 10, 16, 255 };
			tokens::col_text = xdraw::color{ 236, 248, 255, 248 };
			tokens::col_text_dim = xdraw::color{ 138, 218, 250, 126 };
			tokens::col_card = xdraw::color{ 10, 16, 24, 222 };
			tokens::col_elevated = xdraw::color{ 17, 26, 38, 244 };
			break;
		case 2: // Fatality Crimson — Velvet Neon Rose
			tokens::col_accent = xdraw::color{ 255, 54, 108, 255 };
			tokens::col_dark = xdraw::color{ 12, 6, 10, 255 };
			tokens::col_text = xdraw::color{ 255, 236, 242, 248 };
			tokens::col_text_dim = xdraw::color{ 255, 112, 148, 126 };
			tokens::col_card = xdraw::color{ 18, 10, 15, 224 };
			tokens::col_elevated = xdraw::color{ 29, 16, 23, 244 };
			break;
		}
		this->sync_theme_style( );
	}

	void menu::sync_theme_style( ) const
	{
		auto& style = xui::ctx( ).style;
		style.rounding = 4.0f;
		style.button_rounding = 3.0f;
		style.combo_rounding = 3.0f;
		style.keybind_rounding = 3.0f;
		style.popup_rounding = 4.0f;
		style.combo_popup_rounding = 4.0f;
		style.picker_popup_rounding = 4.0f;
		style.text_input_rounding = 3.0f;
		style.border_thickness = 1.0f;

		style.window_bg = tokens::col_dark.alpha( 244 );
		style.window_border = tokens::col_accent.alpha( 52 );
		style.child_bg = tokens::col_card;
		style.child_border = tokens::col_accent.alpha( 30 );
		style.checkbox_size = 13.0f;
		style.checkbox_rounding = 2.0f;
		style.checkbox_bg = tokens::col_elevated.alpha( 195 );
		style.checkbox_border = tokens::col_accent.alpha( 115 );
		style.checkbox_mark = tokens::col_accent;
		style.checkbox_mark_icon = tokens::col_dark;
		style.slider_h = 3.0f;
		style.slider_rounding = 1.0f;
		style.slider_track = xdraw::color{ 255, 255, 255, 28 };
		style.slider_fill = tokens::col_accent;
		style.button_bg = tokens::col_card;
		style.button_border = tokens::col_accent.alpha( 42 );
		style.button_hovered = tokens::col_elevated.alpha( 220 );
		style.button_active = tokens::col_accent;
		style.keybind_bg = tokens::col_card;
		style.keybind_border = tokens::col_accent.alpha( 42 );
		style.keybind_waiting = tokens::col_accent;
		style.combo_bg = tokens::col_card;
		style.combo_border = tokens::col_accent.alpha( 42 );
		style.combo_arrow = tokens::col_text_dim;
		style.combo_hovered = tokens::col_elevated.alpha( 220 );
		style.combo_popup_bg = tokens::col_elevated.alpha( 244 );
		style.combo_popup_border = tokens::col_accent.alpha( 85 );
		style.combo_popup_item_hovered = tokens::col_accent.alpha( 55 );
		style.combo_popup_item_selected = tokens::col_accent.alpha( 42 );
		style.popup_bg = tokens::col_elevated.alpha( 244 );
		style.popup_border = tokens::col_accent.alpha( 85 );
		style.picker_bg = tokens::col_card;
		style.picker_border = tokens::col_accent.alpha( 52 );
		style.picker_popup_bg = tokens::col_elevated.alpha( 244 );
		style.picker_popup_border = tokens::col_accent.alpha( 85 );
		style.text_input_bg = tokens::col_card;
		style.text_input_border = tokens::col_accent.alpha( 55 );
		style.separator = tokens::col_accent.alpha( 30 );
		style.text = tokens::col_text;
		style.text_dim = tokens::col_text_dim;
		style.accent = tokens::col_accent;
	}

	void menu::draw_top_bar( float w )
	{
		auto& dl = xui::draw::current( );
		const auto& input = xui::ctx( ).input;

		const auto content_x = this->m_x + tokens::gap;
		const auto bar_y = this->m_anim_y + tokens::gap + tokens::subtab_bar_h + tokens::gap;

		const auto& def = k_subtab_defs[ this->m_tab ];
		const auto subtab_count = def.count;

		const auto inner_pad{ 4.0f };
		const auto subtab_h = tokens::subtab_bar_h - inner_pad * 2.0f;
		const auto util_w = inner_pad + subtab_h + inner_pad;
		const auto search_anim =
			xui::anim::lerp( xui::fnv1a( "menu_topbar_search_anim" ), this->m_search_open ? 1.0f : 0.0f, 18.0f );
		const auto normal_interactive = search_anim < 0.03f;

		const auto subtabs_w = w - util_w - tokens::gap;
		const auto btn_w = ( subtabs_w - inner_pad * 2.0f ) / static_cast<float>( subtab_count );

		dl.rect_filled( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, tokens::col_card,
						xdraw::corner_radius{ tokens::card_rounding } );
		dl.rect_filled( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, tokens::col_card,
						xdraw::corner_radius{ tokens::card_rounding } );

		const auto by = bar_y + ( tokens::subtab_bar_h - subtab_h ) * 0.5f;
		const auto pill_target_x = inner_pad + btn_w * static_cast<float>( this->m_subtab );

		if ( this->m_subtab_pill_tab != this->m_tab || this->m_subtab_pill_x < 0.0f )
		{
			this->m_subtab_pill_x = pill_target_x;
			this->m_subtab_pill_tab = this->m_tab;
		}
		else
		{
			const auto dt = xdraw::delta_time( );
			this->m_subtab_pill_x += ( pill_target_x - this->m_subtab_pill_x ) * std::min( 18.0f * dt, 1.0f );
		}

		if ( subtab_count > 0 )
		{
			constexpr auto sub_skew{ 7.0f };
			const auto pill_x = content_x + this->m_subtab_pill_x;
			detail::draw_parallelogram( dl, pill_x + 2.0f, by, btn_w - 4.0f, subtab_h, sub_skew,
										tokens::col_accent.alpha( 28 ), tokens::col_accent.alpha( 115 ), 1.0f );
			dl.line( pill_x + 4.0f, by + subtab_h - 1.0f, pill_x + btn_w - sub_skew - 4.0f, by + subtab_h - 1.0f,
					 tokens::col_accent, 2.0f );
			xdraw::get_glow( ).line( pill_x + 4.0f, by + subtab_h - 1.0f, pill_x + btn_w - sub_skew - 4.0f, by + subtab_h - 1.0f,
									 tokens::col_accent.alpha( 150 ), 3.0f );
		}

		for ( auto i = 0; i < subtab_count; ++i )
		{
			const auto bx = content_x + inner_pad + btn_w * i;
			const auto btn = xui::rect{ bx, by, btn_w, subtab_h };

			const auto hovered = input.in_rect( btn );
			const auto is_active = ( this->m_subtab == i );

			if ( normal_interactive && hovered && input.mouse_clicked && !xui::ctx( ).overlay_blocking( ) )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				this->m_subtab = i;
				this->m_saved_subtabs[ this->m_tab ] = i;
			}

			const auto active_anim = xui::anim::lerp( xui::fnv1a( "subtab_text" ) + i, is_active ? 1.0f : 0.0f, 12.0f );
			const auto hover_anim =
				xui::anim::lerp( xui::fnv1a( "subtab_hover" ) + i, hovered && !is_active ? 1.0f : 0.0f, 14.0f );

			if ( hover_anim > 0.01f )
			{
				dl.rect_filled( btn.x, btn.y, btn.w, btn.h,
								tokens::col_elevated.alpha( static_cast<std::uint8_t>( 90.0f * hover_anim ) ),
								xdraw::corner_radius{ tokens::btn_rounding } );
			}

			const auto [ tw, th ] = xdraw::measure_text( def.names[ i ] );
			const auto tx = std::floor( btn.x + ( btn.w - tw ) * 0.5f );
			const auto ty = std::floor( btn.y + ( btn.h - th ) * 0.5f );

			auto text_col = xui::lerp( tokens::col_text_dim, tokens::col_text, active_anim );
			text_col = xui::lerp( text_col, tokens::col_text, hover_anim * 0.45f );
			dl.text( tx, ty, def.names[ i ], text_col );
		}

		const auto util_x = content_x + subtabs_w + tokens::gap;

		{
			const auto bx = util_x + inner_pad;
			const auto by = bar_y + ( tokens::subtab_bar_h - subtab_h ) * 0.5f;
			const auto btn = xui::rect{ bx, by, subtab_h, subtab_h };
			const auto hovered = input.in_rect( btn );
			const auto hover_anim = xui::anim::lerp( xui::fnv1a( "menu_search_btn" ), hovered ? 1.0f : 0.0f, 14.0f );
			if ( hover_anim > 0.01f )
			{
				dl.rect_filled( bx, by, subtab_h, subtab_h,
								tokens::col_card.alpha( static_cast<std::uint8_t>( 120.0f * hover_anim ) ),
								xdraw::corner_radius{ tokens::btn_rounding } );
			}

			if ( this->m_textures.search.resource )
			{
				const auto iw = static_cast<float>( this->m_textures.search.width );
				const auto ih = static_cast<float>( this->m_textures.search.height );
				dl.image( std::floor( bx + ( subtab_h - iw ) * 0.5f ), std::floor( by + ( subtab_h - ih ) * 0.5f ), iw,
						  ih, this->m_textures.search.resource.get( ),
						  xui::lerp( tokens::col_text_dim, tokens::col_text, hover_anim ) );
			}

			if ( normal_interactive && hovered && input.mouse_clicked && !xui::ctx( ).overlay_blocking( ) )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				this->m_search_open = true;
				this->m_search_query.clear( );
				this->rebuild_search_index( );
				return;
			}
		}

		if ( search_anim > 0.01f )
		{
			const auto t = search_anim * search_anim * ( 3.0f - 2.0f * search_anim );
			const auto panel_w = std::lerp( util_w, w, t );
			const auto panel_x = content_x + w - panel_w;
			const auto panel_y = bar_y;
			const auto panel_h = tokens::subtab_bar_h;
			const auto panel_rounding = tokens::card_rounding;
			const auto panel_alpha = static_cast<std::uint8_t>( std::clamp( 190.0f + 55.0f * t, 0.0f, 245.0f ) );

			dl.rect_filled( panel_x, panel_y, panel_w, panel_h,
							tokens::col_dark.alpha( static_cast<std::uint8_t>( 225.0f * t ) ),
							xdraw::corner_radius{ panel_rounding } );
			dl.rect_filled_blurred( panel_x, panel_y, panel_w, panel_h, xdraw::corner_radius{ panel_rounding },
									xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( 130.0f * t ) } );
			dl.rect_filled( panel_x, panel_y, panel_w, panel_h, tokens::col_elevated.alpha( panel_alpha ),
							xdraw::corner_radius{ panel_rounding } );

			const auto close_w = subtab_h;
			const auto close_x = panel_x + panel_w - inner_pad - close_w;
			const auto close_y = bar_y + ( tokens::subtab_bar_h - subtab_h ) * 0.5f;
			const auto close_rect = xui::rect{ close_x, close_y, close_w, subtab_h };
			const auto close_hovered = input.in_rect( close_rect );
			const auto close_anim =
				xui::anim::lerp( xui::fnv1a( "menu_search_close" ), close_hovered ? 1.0f : 0.0f, 14.0f );
			const auto close_bg = xui::lerp( tokens::col_card.alpha( 0 ), tokens::col_accent.alpha( 80 ), close_anim );

			if ( panel_w > util_w + 24.0f )
			{
				const auto input_pad = inner_pad + 8.0f;
				const auto input_x = panel_x + input_pad;
				const auto input_y = bar_y + ( tokens::subtab_bar_h - subtab_h ) * 0.5f;
				const auto input_w = std::max( 24.0f, panel_w - input_pad - close_w - inner_pad * 2.0f );

				dl.push_clip( panel_x + inner_pad, panel_y, panel_w - inner_pad * 2.0f, panel_h );

				if ( auto* win = xui::layout::current_window( ) )
				{
					const auto saved_bounds = win->bounds;
					const auto saved_cursor_x = win->cursor_x;
					const auto saved_cursor_y = win->cursor_y;
					const auto saved_line_h = win->line_h;

					win->bounds.w = input_x - win->bounds.x + input_w + xui::ctx( ).style.window_pad_x;
					xui::layout::set_cursor( input_x - this->m_x, input_y - this->m_y );

					xui::push_style_var( xui::style_var::text_input_h, subtab_h );
					xui::push_style_var( xui::style_var::text_input_rounding, tokens::btn_rounding );
					xui::push_style_color( xui::style_col::text_input_bg, tokens::col_card.alpha( 0 ) );
					xui::push_style_color( xui::style_col::text_input_border, tokens::col_card.alpha( 0 ) );
					xui::text_input( "##menu_search_input", this->m_search_query, 96, "i want to find..." );
					xui::pop_style_color( 2 );
					xui::pop_style_var( 2 );

					win->bounds = saved_bounds;
					win->cursor_x = saved_cursor_x;
					win->cursor_y = saved_cursor_y;
					win->line_h = saved_line_h;
				}

				dl.pop_clip( );
			}

			dl.rect_filled( close_x, close_y, close_w, subtab_h, close_bg,
							xdraw::corner_radius{ tokens::btn_rounding } );

			const auto cx = close_x + close_w * 0.5f;
			const auto cy = close_y + subtab_h * 0.5f;
			const auto span = 4.0f;
			auto x_col = xui::lerp( tokens::col_text_dim.alpha( static_cast<std::uint8_t>( 180.0f * t ) ),
									tokens::col_text, std::max( close_anim, t ) );
			dl.line( cx - span, cy - span, cx + span, cy + span, x_col, 1.3f );
			dl.line( cx - span, cy + span, cx + span, cy - span, x_col, 1.3f );

			if ( close_hovered && input.mouse_clicked )
			{
				xui::ctx( ).widget_clicked = true;
				xui::ctx( ).active_window = xui::null_id;
				this->close_search( );
			}

			for ( const auto key : input.key_presses( ) )
			{
				if ( key == SDL_SCANCODE_ESCAPE )
				{
					this->close_search( );
					break;
				}
			}
		}
	}

} // namespace rendering
