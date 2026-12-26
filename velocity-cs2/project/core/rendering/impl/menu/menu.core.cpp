#include <pch/platform.hpp>
#include <core/settings.hpp>
#include <utilities/utf8_text.hpp>
#include <core/rendering/rendering.hpp>
#include <core/features/changer/panorama_preview.hpp>
#include <core/systems/lua/lua_engine.hpp>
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
				 category_lower.find( "velocity hud" ) != std::string::npos || category_lower == "hud" || category_lower == "watermark" )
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

		static inline void draw_chamfered_box( xdraw::draw_list& dl, float x, float y, float w, float h, float cut,
											   xdraw::color fill, xdraw::color border = xdraw::color{ 0, 0, 0, 0 },
											   float border_thick = 1.0f )
		{
			const float c = std::clamp( cut, 0.0f, std::min( w, h ) * 0.45f );
			const float pts[ 16 ]{
				x + c,     y,
				x + w - c, y,
				x + w,     y + c,
				x + w,     y + h - c,
				x + w - c, y + h,
				x + c,     y + h,
				x,         y + h - c,
				x,         y + c
			};
			if ( fill.a > 0 ) dl.convex_filled( pts, fill );
			if ( border.a > 0 && border_thick > 0.0f ) dl.polyline( pts, border, true, border_thick );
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
		constexpr auto tab_extensions =
			R"(<svg width="24" height="24" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M8.5 7.25L4 12L8.5 16.75M15.5 7.25L20 12L15.5 16.75M13.75 5.5L10.25 18.5" stroke="white" stroke-width="1.65" stroke-linecap="round" stroke-linejoin="round"/></svg>)";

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
		constexpr std::array<const char*, 8> tab_svgs{ svgs::tab_rage,	svgs::tab_legit, svgs::tab_player,
													   svgs::tab_world, svgs::tab_skins, svgs::tab_misc,
													   svgs::tab_config, svgs::tab_extensions };
		for ( auto i = 0; i < 8; ++i )
		{
			this->m_textures.tabs[ i ].resource =
				xdraw::load_svg( tab_svgs[ i ], tab_target * 2.0f / 24.0f, &this->m_textures.tabs[ i ].width,
								 &this->m_textures.tabs[ i ].height, true );
		}

		this->m_intro_base_graphics_ready = true;
	}

	void menu::rebuild_search_index( )
	{
		this->m_filtered_query.reset( );
		this->m_search_entries.clear( );

		const auto all_settings = xui::binds::all( );
		this->m_search_entries.reserve( all_settings.size( ) );

		for ( const auto* setting : all_settings )
		{
			if ( !setting || setting->name.empty( ) || setting->category == "lua widget" )
			{
				continue;
			}

			search_entry entry{ };
			entry.name = setting->name;
			const auto& misc = settings::g_misc;
			if ( setting == &misc.m_hud.m_velocity.chart ) entry.name = "velocity graph";
			if ( setting == &misc.m_hud.m_hat.enabled ) entry.name = "china hat";
			if ( setting == &settings::g_movement.m_player_trail.enabled ) entry.name = "movement trail";
			if ( setting == &misc.m_projectile_trajectory.enabled ) entry.name = "grenade prediction";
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
			if ( setting == &misc.m_dlight.enabled )
			{
				entry.tab = 5;
				entry.subtab = 1;
			}
			entry.bind_key = setting->bind.key;

			this->m_search_entries.emplace_back( std::move( entry ) );
		}
		std::stable_sort( this->m_search_entries.begin( ), this->m_search_entries.end( ), []( const auto& a, const auto& b ) {
			return std::tie( a.name_lower, a.category_lower ) < std::tie( b.name_lower, b.category_lower );
		} );
	}

	void menu::close_search( )
	{
		this->m_search_open = false;
		xui::ctx( ).active_text_input = xui::null_id;
		this->m_search_query.clear( );
		this->m_filtered_query.reset( );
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
		this->m_tab = std::clamp( chosen.tab, 0, static_cast<int>( tab::count ) - 1 );
		this->m_subtab = std::clamp( chosen.subtab, 0, k_subtab_defs[ this->m_tab ].count - 1 );
		this->m_saved_subtabs[ this->m_tab ] = this->m_subtab;
		xui::set_highlight_target( chosen.name, 1.2f );
		this->close_search( );
	}

	void menu::draw_search_results( float x, float y, float w, float h )
	{
		xui::layout::set_cursor( x - this->m_x, y - this->m_y );
		if ( this->m_filtered_query != this->m_search_query )
		{
			this->m_search_visible_indices.clear( );

			auto query_lower = detail::to_lower_copy( this->m_search_query );
			// Enter activates the first result. Prefer names over category matches.
			for ( int rank = 0; rank < ( query_lower.empty( ) ? 1 : 3 ); ++rank )
			{
				for ( std::size_t i = 0; i < this->m_search_entries.size( ); ++i )
				{
					const auto& it = this->m_search_entries[ i ];
					const auto match = it.name_lower.find( query_lower );
					const int priority = match == 0 ? 0 : match != std::string::npos ? 1 :
						it.category_lower.find( query_lower ) != std::string::npos ? 2 : 3;
					if ( priority == rank ) this->m_search_visible_indices.emplace_back( i );
				}
			}
			this->m_filtered_query = this->m_search_query;
		}

		if ( xui::begin_child( "##menu_search_results", w, h, true ) )
		{
			if ( this->m_search_visible_indices.empty( ) )
				xui::text( "No matching settings", tokens::col_text_dim );
			for ( std::size_t i = 0; i < this->m_search_visible_indices.size( ); ++i )
			{
				const auto& item = this->m_search_entries[ this->m_search_visible_indices[ i ] ];

				const auto avail_w = xui::layout::avail( ).first;
				const auto row_h = 44.0f;
				const auto row = xui::layout::item( avail_w, row_h );
				if ( row.bottom( ) <= y || row.y >= y + h ) continue;
				const auto hovered = xui::ctx( ).input.in_rect( row );
				const auto row_anim = xui::anim::lerp( xui::fnv1a( "search_row" ) + static_cast<std::uintptr_t>( i ),
													   hovered ? 1.0f : 0.0f, 12.0f );

				auto& dl = xui::draw::current( );
				const auto& st = xui::ctx( ).style;
				const auto row_bg = xui::lerp( tokens::col_card, tokens::col_accent.alpha( st.tui_mode ? 210 : 90 ), row_anim * ( st.tui_mode ? 0.95f : 0.35f ) );
				if ( st.chamfer > 0.0f )
				{
					xui::draw::chamfer_box( dl, row.x, row.y, row.w, row.h, 4.0f, row_bg,
											hovered ? tokens::col_accent.alpha( 95 ) : st.child_border, 1.0f );
				}
				else if ( st.tui_mode )
				{
					dl.rect_filled( row.x, row.y, row.w, row.h, row_bg, xdraw::corner_radius{ 0.0f } );
					dl.rect( row.x, row.y, row.w, row.h, hovered ? tokens::col_accent : st.child_border, xdraw::corner_radius{ 0.0f }, 1.0f );
				}
				else
				{
					dl.rect_filled( row.x, row.y, row.w, row.h, row_bg, xdraw::corner_radius{ 8.0f } );
				}

				const auto label_col = st.tui_mode
										   ? xui::lerp( tokens::col_text, st.checkbox_mark_icon, row_anim )
										   : xui::lerp( tokens::col_text, tokens::col_dark, row_anim * 0.2f );
				const auto sub_col = st.tui_mode
										 ? xui::lerp( tokens::col_text_dim, st.checkbox_mark_icon, row_anim * 0.85f )
										 : tokens::col_text_dim;
				const auto name_th = xdraw::measure_text( item.name ).second;
				const auto subtitle = item.category.empty( ) ? "misc" : item.category.c_str( );
				const auto sub_th = xdraw::measure_text( subtitle ).second;
				const auto block_h = name_th + 3.0f + sub_th;
				const auto text_start_y = row.y + ( row.h - block_h ) * 0.5f;
				const auto name_y = text_start_y;
				const float text_x = st.tui_mode ? ( row.x + 14.0f ) : ( row.x + 8.0f );
				if ( st.tui_mode && hovered )
				{
					dl.text( row.x + 5.0f, name_y, ">", label_col );
				}
				const float badge_w = item.bind_key ? xdraw::measure_text( xui::key_name( item.bind_key ) ).first + 24.f : 0.f;
				const float available = row.right( ) - text_x - 8.f - badge_w;
				dl.text( text_x, name_y, xui::truncate( item.name, available ), label_col );

				const auto sub_y = name_y + name_th + 3.0f;
				dl.text( text_x, sub_y, xui::truncate( subtitle, available ), sub_col.alpha( 185 ) );

				if ( item.bind_key != 0 )
				{
					const auto key = xui::key_name( item.bind_key );
					const auto [ kw, kh ] = xdraw::measure_text( key );
					const auto bh = 20.0f;
					const auto bw = kw + 16.0f;
					const auto bx = row.right( ) - bw - 6.0f;
					const auto by = row.y + ( row.h - bh ) * 0.5f;
					xui::draw::themed_control( dl, bx, by, bw, bh, tokens::col_card, st.keybind_border, st, 5.0f, 0.0f );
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

		// Fullscreen intro blur + dark tint scrim.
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

		// Per-letter accent gradient + staggered slide-up animation.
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
		static std::uint32_t last_seen_accent = std::uint32_t( settings::g_misc.menu_accent.value );
		const auto cur_accent = std::uint32_t( settings::g_misc.menu_accent.value );
		if ( cur_accent != last_seen_accent )
		{
			settings::g_misc.menu_accent_custom.value = true;
			last_seen_accent = cur_accent;
		}
		this->apply_theme_preset( settings::g_misc.menu_theme.value );
		last_seen_accent = std::uint32_t( settings::g_misc.menu_accent.value );
		if ( this->draw_intro( ) )
		{
			return;
		}
		xui::begin( );
		this->sync_theme_style( );
		{
			const auto dt = xdraw::delta_time( );
			this->m_open_anim = this->m_open ? 1.0f : 0.0f;

			if ( !this->m_open )
			{
				velocity::lua::g_engine.update_menu_state( this->m_x, this->m_y, this->m_w, this->m_h, 0.f );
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

			constexpr float eased = 1.0f;
			// Optional fullscreen blurred backdrop behind open menu
			if ( settings::g_misc.menu_backdrop_blur.value && eased > 0.03f && vp_w > 100.0f && vp_h > 100.0f )
			{
				auto& bg_dl = xdraw::get( xdraw::layer::middle );
				bg_dl.rect_filled_blurred( 0.0f, 0.0f, vp_w, vp_h, xdraw::corner_radius{ 0.0f } );
				bg_dl.rect_filled( 0.0f, 0.0f, vp_w, vp_h,
								   xdraw::color{ 5, 6, 10, static_cast<std::uint8_t>( 95.0f * eased ) } );
			}
			// Fullscreen parallax atmospheric snowfall behind the open menu
			if ( settings::g_misc.menu_snow.value && eased > 0.03f && vp_w > 100.0f &&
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
			float anim_y = this->m_y;
			this->m_anim_y = anim_y;
			if ( !xui::begin_window( "##menu", this->m_x, anim_y, this->m_w, this->m_h, false, 200.0f, 200.0f, eased ) )
			{
				xui::end( );
				return;
			}
			this->m_anim_y = anim_y;
			this->m_y = anim_y;

			auto* active_font = ( this->m_theme_preset == 1 && rendering::g_fonts.mono[ rendering::fonts::size::normal ] )
									? rendering::g_fonts.mono[ rendering::fonts::size::normal ]
									: rendering::g_fonts.inter_bold[ rendering::fonts::size::normal ];
			xdraw::push_font( active_font );
			auto& dl = xui::draw::current( );
			const auto wx = this->m_x;
			const auto wy = anim_y;
			const auto ww = this->m_w;
			const auto wh = this->m_h;

			// Theme backdrop character (clipped to menu bounds):
			// 0: Default       — Obsidian Violet (inset top/bottom wash + dot grid)
			// 1: Soft Terminal — pure Linux TUI (monospace, crisp 0px frames, bottom statusbar)
			// 2: Cold Steel    — metallic top sheen gradient + crisp specular top bevel
			// 3: Ember Dark    — warm forged obsidian + rounded ember bottom/top warmth
			// 4: Neon          — electric cyber-HUD with crosshair grid + glowing top beam
			{
				dl.push_clip( wx, wy, ww, wh );
				const auto accent = tokens::col_accent;
				const float r_inset = std::max( xui::ctx( ).style.rounding, xui::ctx( ).style.chamfer ) + 1.0f;

				if ( this->m_theme_preset == 0 )
				{
					// Default: harmonic accent-driven top/bottom wash inset cleanly inside chamfered corners
					auto hsv_alt = xui::rgb_to_hsv( accent );
					hsv_alt.h = std::fmod( hsv_alt.h + 28.0f, 360.0f );
					hsv_alt.s = std::clamp( hsv_alt.s * 0.92f, 0.25f, 1.0f );
					hsv_alt.v = std::clamp( std::max( hsv_alt.v, 0.85f ), 0.0f, 1.0f );
					const auto accent_alt = xui::hsv_to_rgb( hsv_alt );

					dl.rect_filled_gradient( wx + r_inset, wy + 1.0f, ww - r_inset * 2.0f, 138.0f,
											 accent.alpha( 46 ), accent_alt.alpha( 30 ),
											 accent.alpha( 0 ), accent_alt.alpha( 0 ) );
					dl.rect_filled_gradient( wx + r_inset, wy + 1.0f, ww - r_inset * 2.0f, 2.5f,
											 accent.alpha( 240 ), accent_alt.alpha( 240 ),
											 accent.alpha( 195 ), accent_alt.alpha( 195 ) );
					xdraw::get_glow( ).rect_filled( wx + r_inset + 4.0f, wy + 1.0f, ww - ( r_inset + 4.0f ) * 2.0f, 3.0f,
													accent.alpha( 155 ) );
					dl.rect_filled_gradient( wx + r_inset, wy + wh - 110.0f, ww - r_inset * 2.0f, 109.0f,
											 accent.alpha( 0 ), accent_alt.alpha( 0 ),
											 accent_alt.alpha( 24 ), accent.alpha( 32 ) );
					const auto dot_col = accent.alpha( 24 );
					for ( float gy = wy + 18.0f; gy < wy + wh - 12.0f; gy += 22.0f )
					{
						for ( float gx = wx + 18.0f; gx < wx + ww - 12.0f; gx += 22.0f )
						{
							dl.rect_filled( gx, gy, 1.5f, 1.5f, dot_col );
						}
					}
				}
				else if ( this->m_theme_preset == 1 )
				{
					// Soft Terminal (TUI): razor-clean terminal canvas + tmux/btop bottom statusline
					const float sb_h = 20.0f;
					const float sb_y = wy + wh - sb_h;
					dl.rect_filled( wx + 1.0f, sb_y, ww - 2.0f, sb_h - 1.0f,
									tokens::col_card.alpha( std::min<std::uint8_t>( 255, tokens::col_card.a ) ),
									xdraw::corner_radius{ 0.0f } );
					dl.line( wx + 1.0f, sb_y, wx + ww - 1.0f, sb_y, xui::ctx( ).style.child_border, 1.0f );

					auto* sf = rendering::g_fonts.mono[ rendering::fonts::size::petite ];
					const char* left_hint = " [INS] menu   [LMB] toggle   [RMB] keybind   [ESC] close";
					const char* right_tag = "VELOCITY // TUI ";
					const auto [ lw, lh ] = xdraw::measure_text( left_hint, sf );
					const auto [ rw, rh ] = xdraw::measure_text( right_tag, sf );
					dl.text( wx + 6.0f, std::floor( sb_y + ( sb_h - lh ) * 0.5f ), left_hint, tokens::col_text_dim, sf );
					dl.text( wx + ww - rw - 6.0f, std::floor( sb_y + ( sb_h - rh ) * 0.5f ), right_tag, accent, sf );
				}
				else if ( this->m_theme_preset == 2 )
				{
					// Cold Steel: accent-reflected brushed metallic top sheen inset cleanly inside chamfered corners
					const auto steel_tint = xui::lerp( xdraw::color{ 205, 224, 245, 255 }, accent, 0.42f );
					dl.rect_filled_gradient( wx + r_inset, wy + 1.0f, ww - r_inset * 2.0f, wh * 0.44f,
											 steel_tint.alpha( 30 ), steel_tint.alpha( 24 ),
											 steel_tint.alpha( 0 ), steel_tint.alpha( 0 ) );
					dl.rect_filled_gradient( wx + r_inset, wy + wh - 84.0f, ww - r_inset * 2.0f, 83.0f,
											 accent.alpha( 0 ), accent.alpha( 0 ),
											 accent.alpha( 18 ), accent.alpha( 14 ) );
					dl.line( wx + r_inset, wy + 1.0f, wx + ww - r_inset, wy + 1.0f, steel_tint.alpha( 78 ), 1.0f );
					dl.line( wx + r_inset, wy + 2.0f, wx + ww - r_inset, wy + 2.0f, accent.alpha( 90 ), 1.0f );
				}
				else if ( this->m_theme_preset == 3 )
				{
					// Ember Dark: forged obsidian bathed in accent ember warmth (properly rounded corners)
					const float cr = std::max( 0.0f, xui::ctx( ).style.rounding - 1.0f );
					dl.rect_filled_gradient( wx + 1.0f, wy + 1.0f, ww - 2.0f, 118.0f,
											 accent.alpha( 36 ), accent.alpha( 24 ),
											 accent.alpha( 0 ), accent.alpha( 0 ),
											 xdraw::corner_radius{ cr, cr, 0.0f, 0.0f } );
					dl.rect_filled_gradient( wx + 1.0f, wy + wh - 140.0f, ww - 2.0f, 139.0f,
											 accent.alpha( 0 ), accent.alpha( 0 ),
											 accent.alpha( 44 ), accent.alpha( 30 ),
											 xdraw::corner_radius{ 0.0f, 0.0f, cr, cr } );
					dl.line( wx + r_inset, wy + 1.0f, wx + ww - r_inset, wy + 1.0f,
							 xui::lerp( xdraw::color{ 255, 226, 200, 255 }, accent, 0.45f ).alpha( 68 ), 1.0f );
					dl.line( wx + r_inset + 24.0f, wy + 2.0f, wx + ww - r_inset - 24.0f, wy + 2.0f,
							 accent.alpha( 165 ), 1.5f );
					xdraw::get_glow( ).line( wx + r_inset + 28.0f, wy + 2.0f, wx + ww - r_inset - 28.0f, wy + 2.0f,
											 accent.alpha( 95 ), 3.0f );
				}
				else if ( this->m_theme_preset == 4 )
				{
					// Neon: harmonic cyber-HUD void with '+' crosshair grid + electric top beam & bloom
					auto hsv_alt = xui::rgb_to_hsv( accent );
					hsv_alt.h = std::fmod( hsv_alt.h + 34.0f, 360.0f );
					hsv_alt.s = std::clamp( hsv_alt.s * 0.95f, 0.35f, 1.0f );
					hsv_alt.v = 1.0f;
					const auto neon_alt = xui::hsv_to_rgb( hsv_alt );

					dl.rect_filled_gradient( wx + r_inset, wy + 1.0f, ww - r_inset * 2.0f, 128.0f,
											 accent.alpha( 52 ), neon_alt.alpha( 34 ),
											 accent.alpha( 0 ), neon_alt.alpha( 0 ) );
					dl.rect_filled_gradient( wx + r_inset, wy + wh - 110.0f, ww - r_inset * 2.0f, 109.0f,
											 accent.alpha( 0 ), neon_alt.alpha( 0 ),
											 neon_alt.alpha( 26 ), accent.alpha( 36 ) );
					dl.rect_filled_gradient( wx + r_inset, wy + 1.0f, ww - r_inset * 2.0f, 2.0f,
											 accent.alpha( 250 ), neon_alt.alpha( 250 ),
											 accent.alpha( 205 ), neon_alt.alpha( 205 ) );
					xdraw::get_glow( ).rect_filled( wx + r_inset + 4.0f, wy + 1.0f, ww - ( r_inset + 4.0f ) * 2.0f, 3.0f,
													accent.alpha( 175 ) );
					const auto cross_col = accent.alpha( 28 );
					for ( float gy = wy + 28.0f; gy < wy + wh - 18.0f; gy += 32.0f )
					{
						for ( float gx = wx + 24.0f; gx < wx + ww - 18.0f; gx += 32.0f )
						{
							dl.line( gx - 2.0f, gy, gx + 2.0f, gy, cross_col, 1.0f );
							dl.line( gx, gy - 2.0f, gx, gy + 2.0f, cross_col, 1.0f );
						}
					}
				}
				else // 5: Skeet (GameSense) — classic subtle dark diagonal carbon-weave background texture
				{
					const auto weave_a = static_cast<std::uint8_t>( std::min<int>( 255, tokens::col_dark.a ) );
					const xdraw::color weave_dark{ 14, 14, 14, static_cast<std::uint8_t>( weave_a * 0.55f ) };
					const xdraw::color weave_hi{ 30, 30, 30, static_cast<std::uint8_t>( weave_a * 0.45f ) };
					for ( float gy = wy + 10.0f; gy < wy + wh - 8.0f; gy += 6.0f )
					{
						const float row_shift = ( static_cast<int>( ( gy - wy ) / 6.0f ) & 1 ) ? 3.0f : 0.0f;
						for ( float gx = wx + 8.0f + row_shift; gx < wx + ww - 8.0f; gx += 6.0f )
						{
							dl.rect_filled( gx, gy, 2.0f, 2.0f, weave_dark );
							dl.rect_filled( gx + 2.0f, gy + 2.0f, 1.0f, 1.0f, weave_hi );
						}
					}
				}

				if ( settings::g_misc.menu_snow.value )
				{
					dl.rect_filled_gradient( wx + r_inset, wy + ( this->m_theme_preset == 5 ? 9.0f : 1.0f ), ww - r_inset * 2.0f, 44.0f,
											 xdraw::color{ 210, 238, 255, 14 }, xdraw::color{ 210, 238, 255, 14 },
											 xdraw::color{ 210, 238, 255, 0 }, xdraw::color{ 210, 238, 255, 0 } );
				}
				dl.pop_clip( );
			}

			const float side_pad = ( this->m_theme_preset == 5 ) ? 13.0f : tokens::gap;
			const float top_pad = ( this->m_theme_preset == 5 ) ? 14.0f : tokens::gap;
			const float bot_pad = ( this->m_theme_preset == 5 ) ? 12.0f : tokens::gap;
			const auto nav_x = wx + side_pad;
			const auto nav_y = wy + top_pad;
			const auto nav_w = ww - side_pad * 2.0f;
			const auto nav_h = tokens::subtab_bar_h;

			this->draw_side_bar( nav_w );

			const auto content_x = nav_x;
			const auto content_y = nav_y + nav_h + tokens::gap;
			const auto content_w = nav_w;
			const auto tui_footer_reserve = ( this->m_theme_preset == 1 ) ? 20.0f : 0.0f;
			const auto content_h = wh - top_pad - bot_pad - nav_h - tokens::gap - tui_footer_reserve;

			this->draw_top_bar( content_w );

			const auto body_y = content_y + tokens::subtab_bar_h + tokens::gap;
			const auto body_h = content_h - tokens::subtab_bar_h - tokens::gap;
			const auto col_w = ( content_w - tokens::gap ) * 0.5f;

			this->m_body_x = content_x;
			this->m_body_y = body_y;
			this->m_body_w = content_w;
			this->m_body_h = body_h;
			xui::layout::set_cursor( content_x - wx, body_y - wy );

			velocity::lua::g_engine.update_menu_state( this->m_x, this->m_anim_y, this->m_w, this->m_h, this->m_open_anim );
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
			case 7:
				this->draw_extensions( col_w );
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

		const float side_pad = ( this->m_theme_preset == 5 ) ? 13.0f : tokens::gap;
		const float top_pad = ( this->m_theme_preset == 5 ) ? 14.0f : tokens::gap;
		const auto nav_x = this->m_x + side_pad;
		const auto nav_y = this->m_anim_y + top_pad;
		const auto nav_h = tokens::subtab_bar_h;
		const auto pad{ 4.0f };
		const auto item_h = nav_h - pad * 2.0f;
		const auto& st = xui::ctx( ).style;
		const float skew = ( this->m_theme_preset == 0 ) ? 7.0f : ( this->m_theme_preset == 4 ? 8.0f : 0.0f );

		// Top nav bar strip background (chamfered / TUI / Skeet / rounded to match theme)
		if ( st.chamfer > 0.0f )
		{
			const float nav_cut = std::max( 5.0f, st.chamfer * 0.7f );
			detail::draw_chamfered_box( dl, nav_x, nav_y, w, nav_h, nav_cut,
										tokens::col_card, st.child_border, st.border_thickness );
			if ( this->m_theme_preset == 2 )
			{
				dl.line( nav_x + nav_cut, nav_y + 1.0f, nav_x + w - nav_cut, nav_y + 1.0f,
						 xdraw::color{ 225, 238, 252, 72 }, 1.0f );
			}
			else if ( this->m_theme_preset == 4 )
			{
				dl.line( nav_x + nav_cut, nav_y + 1.0f, nav_x + w - nav_cut, nav_y + 1.0f,
						 tokens::col_accent.alpha( 65 ), 1.0f );
			}
		}
		else if ( st.tui_mode )
		{
			dl.rect_filled( nav_x, nav_y, w, nav_h, tokens::col_card, xdraw::corner_radius{ 0.0f } );
			dl.rect( nav_x, nav_y, w, nav_h, st.child_border, xdraw::corner_radius{ 0.0f }, 1.0f );
		}
		else if ( this->m_theme_preset == 5 )
		{
			dl.rect_filled( nav_x, nav_y, w, nav_h, xdraw::color{ 16, 16, 16, tokens::col_card.a }, xdraw::corner_radius{ 0.0f } );
			dl.rect( nav_x, nav_y, w, nav_h, xdraw::color{ 10, 10, 10, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
			dl.rect( nav_x + 1.0f, nav_y + 1.0f, w - 2.0f, nav_h - 2.0f, xdraw::color{ 46, 46, 46, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
		}
		else
		{
			const float nr = std::min( st.rounding, nav_h * 0.45f );
			dl.rect_filled( nav_x, nav_y, w, nav_h, tokens::col_card, xdraw::corner_radius{ nr } );
			dl.line( nav_x + nr, nav_y + 1.0f, nav_x + w - nr, nav_y + 1.0f,
					 xdraw::color{ 255, 226, 204, 28 }, 1.0f );
			dl.rect( nav_x, nav_y, w, nav_h, st.child_border, xdraw::corner_radius{ nr }, 1.0f );
		}

		// Left logo badge
		float tabs_start_x = nav_x + pad;
		if ( st.tui_mode )
		{
			const char* brand = " VELOCITY ";
			const auto [ bw, bh ] = xdraw::measure_text( brand );
			const float pill_x = nav_x + pad;
			const float pill_y = nav_y + pad;
			const float pill_w = std::floor( bw + 8.0f );
			dl.rect_filled( pill_x, pill_y, pill_w, item_h, tokens::col_accent, xdraw::corner_radius{ 0.0f } );
			dl.text( std::floor( pill_x + 4.0f ), std::floor( pill_y + ( item_h - bh ) * 0.5f ), brand, st.checkbox_mark_icon );
			tabs_start_x = pill_x + pill_w + 8.0f;
			dl.line( tabs_start_x - 4.0f, nav_y + 5.0f, tabs_start_x - 4.0f, nav_y + nav_h - 5.0f, st.child_border, 1.0f );
		}
		else
		{
			const auto pill_x = nav_x + pad;
			const auto pill_y = nav_y + pad;
			const auto pill_w = item_h + 14.0f;
			if ( skew > 0.0f )
			{
				detail::draw_parallelogram( dl, pill_x, pill_y, pill_w, item_h, skew, tokens::col_accent );
			}
			else if ( this->m_theme_preset == 2 )
			{
				detail::draw_chamfered_box( dl, pill_x, pill_y, pill_w, item_h, 3.5f, tokens::col_accent );
			}
			else if ( this->m_theme_preset == 5 )
			{
				dl.rect_filled_gradient( pill_x, pill_y, pill_w, item_h,
										 xui::lighten( tokens::col_accent, 1.10f ), xui::lighten( tokens::col_accent, 1.10f ),
										 xui::darken( tokens::col_accent, 0.72f ), xui::darken( tokens::col_accent, 0.72f ) );
				dl.rect( pill_x, pill_y, pill_w, item_h, xdraw::color{ 10, 10, 10, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
			}
			else
			{
				dl.rect_filled( pill_x, pill_y, pill_w, item_h, tokens::col_accent, xdraw::corner_radius{ item_h * 0.5f } );
			}

			const auto lw = static_cast<float>( this->m_textures.logo.width ) * .5f;
			const auto lh = static_cast<float>( this->m_textures.logo.height ) * .5f;
			dl.image( pill_x + ( pill_w - lw ) * 0.5f, pill_y + ( item_h - lh ) * 0.5f, lw, lh,
					  this->m_textures.logo.resource.get( ) );
			tabs_start_x = pill_x + pill_w + 6.0f;
		}

		// Horizontal main tabs
		constexpr auto tab_count{ 8 };
		static constexpr const char* tab_labels[ tab_count ]{ "rage", "legit", "player", "world", "skins", "misc", "config", "extensions" };
		// Display order is independent of persisted page indices and script names.
		static constexpr int order[ tab_count ]{ 1, 0, 2, 3, 4, 5, 7, 6 };
		static constexpr const char* tui_labels[ tab_count ]{ "2:rage", "1:legit", "3:player", "4:world", "5:skins", "6:misc", "8:config", "7:ext" };
		const float max_tabs_w = nav_x + w - item_h - pad - 8.f - tabs_start_x;
		float text_w = 0.f, icons_w = 0.f;
		for ( const int i : order )
		{
			text_w += std::ceil( xdraw::measure_text( st.tui_mode ? tui_labels[ i ] : tab_labels[ i ] ).first );
			icons_w += std::ceil( this->m_textures.tabs[ i ].width * .42f ) + 5.f;
		}
		constexpr float step_gap = 4.f;
		const float budget = max_tabs_w - step_gap * ( tab_count - 1 );
		const bool icons = !st.tui_mode && text_w + icons_w + 10.f * tab_count <= budget;
		const auto natural = text_w + ( icons ? icons_w : 0.f );
		const auto pad_x = std::clamp( std::floor( ( budget - natural ) / tab_count ), 0.f, icons ? 18.f : 14.f );
		const auto scale = std::min( 1.f, budget / std::max( 1.f, natural ) );
		auto cur_x = tabs_start_x;

		for ( const int i : order )
		{
			const auto& tex = this->m_textures.tabs[ i ];
			const auto iw = icons ? std::ceil( tex.width * .42f ) : 0.f;
			const auto ih = icons ? std::ceil( tex.height * .42f ) : 0.f;
			const auto raw_label = st.tui_mode ? tui_labels[ i ] : tab_labels[ i ];
			const auto text_budget = std::floor( std::ceil( xdraw::measure_text( raw_label ).first ) * scale );
			const auto label = xui::truncate( raw_label, text_budget );
			const auto [ tw, th ] = xdraw::measure_text( label );
			const auto btn_w = iw + ( icons ? 5.f : 0.f ) + text_budget + pad_x;
			const auto btn = xui::rect{ cur_x, nav_y + pad, btn_w, item_h };
			cur_x += btn_w + step_gap;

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
				const auto fill_a = static_cast<std::uint8_t>( ( this->m_theme_preset == 4 ? 42.0f : 30.0f ) * active_anim );
				const auto border_a = static_cast<std::uint8_t>( ( this->m_theme_preset == 4 ? 175.0f : 135.0f ) * active_anim );
				const auto line_a = static_cast<std::uint8_t>( 255.0f * active_anim );
				if ( this->m_theme_preset == 1 )
				{
					// Soft Terminal (TUI): solid inverted terminal highlight block
					dl.rect_filled( btn.x, btn.y, btn.w, btn.h,
									tokens::col_accent.alpha( static_cast<std::uint8_t>( 245.0f * active_anim ) ),
									xdraw::corner_radius{ 0.0f } );
				}
				else if ( this->m_theme_preset == 2 )
				{
					// Cold Steel: chamfered machined metallic tab + top accent bar
					detail::draw_chamfered_box( dl, btn.x, btn.y, btn.w, btn.h, 3.5f,
												xdraw::color{ 205, 224, 245, static_cast<std::uint8_t>( 24.0f * active_anim ) },
												xdraw::color{ 205, 224, 245, static_cast<std::uint8_t>( 78.0f * active_anim ) }, 1.0f );
					dl.line( btn.x + 4.0f, btn.y + 1.0f, btn.x + btn.w - 4.0f, btn.y + 1.0f,
							 tokens::col_accent.alpha( line_a ), 2.0f );
				}
				else if ( this->m_theme_preset == 3 )
				{
					// Ember Dark: sleek capsule pill + localized warm bottom filament glow
					const float pill_r = btn.h * 0.5f;
					dl.rect_filled( btn.x, btn.y, btn.w, btn.h, tokens::col_accent.alpha( static_cast<std::uint8_t>( 36.0f * active_anim ) ),
									xdraw::corner_radius{ pill_r } );
					dl.rect( btn.x, btn.y, btn.w, btn.h, tokens::col_accent.alpha( static_cast<std::uint8_t>( 115.0f * active_anim ) ),
							 xdraw::corner_radius{ pill_r }, 1.0f );
					dl.line( btn.x + 12.0f, btn.y + btn.h - 1.5f, btn.x + btn.w - 12.0f, btn.y + btn.h - 1.5f,
							 tokens::col_accent.alpha( line_a ), 2.0f );
					xdraw::get_glow( ).line( btn.x + 12.0f, btn.y + btn.h - 1.5f, btn.x + btn.w - 12.0f, btn.y + btn.h - 1.5f,
											 tokens::col_accent.alpha( static_cast<std::uint8_t>( 135.0f * active_anim ) ), 3.5f );
				}
				else if ( this->m_theme_preset == 5 )
				{
					// Skeet: crisp 0px raised #212121 tab with #0C0C0C / #343434 rim + 2px top accent bar
					dl.rect_filled( btn.x, btn.y, btn.w, btn.h,
									xdraw::color{ 31, 31, 31, static_cast<std::uint8_t>( 255.0f * active_anim ) },
									xdraw::corner_radius{ 0.0f } );
					dl.rect( btn.x, btn.y, btn.w, btn.h,
							 xdraw::color{ 54, 54, 54, static_cast<std::uint8_t>( 255.0f * active_anim ) },
							 xdraw::corner_radius{ 0.0f }, 1.0f );
					dl.rect_filled( btn.x + 1.0f, btn.y + 1.0f, btn.w - 2.0f, 2.0f, tokens::col_accent.alpha( line_a ) );
				}
				else
				{
					// Default & Neon: skewed parallelogram matching chamfered panels, flush bottom neon bar
					detail::draw_parallelogram( dl, btn.x, btn.y, btn.w, btn.h, skew,
												tokens::col_accent.alpha( fill_a ),
												tokens::col_accent.alpha( border_a ), 1.0f );
					dl.line( btn.x + 0.5f, btn.y + btn.h - 0.5f, btn.x + btn.w - skew - 0.5f, btn.y + btn.h - 0.5f,
							 tokens::col_accent.alpha( line_a ), 2.0f );
					xdraw::get_glow( ).line( btn.x + 0.5f, btn.y + btn.h - 0.5f, btn.x + btn.w - skew - 0.5f, btn.y + btn.h - 0.5f,
											 tokens::col_accent.alpha( static_cast<std::uint8_t>( ( this->m_theme_preset == 4 ? 195.0f : 155.0f ) * active_anim ) ), 3.0f );
				}
			}
			else if ( hover_anim > 0.01f )
			{
				if ( skew > 0.0f )
				{
					detail::draw_parallelogram( dl, btn.x, btn.y, btn.w, btn.h, skew,
												tokens::col_elevated.alpha( static_cast<std::uint8_t>( 95.0f * hover_anim ) ),
												tokens::col_accent.alpha( static_cast<std::uint8_t>( 65.0f * hover_anim ) ), 1.0f );
				}
				else if ( this->m_theme_preset == 2 )
				{
					detail::draw_chamfered_box( dl, btn.x, btn.y, btn.w, btn.h, 3.5f,
												tokens::col_elevated.alpha( static_cast<std::uint8_t>( 95.0f * hover_anim ) ),
												xdraw::color{ 205, 224, 245, static_cast<std::uint8_t>( 55.0f * hover_anim ) }, 1.0f );
				}
				else if ( this->m_theme_preset == 1 )
				{
					dl.rect_filled( btn.x, btn.y, btn.w, btn.h,
									tokens::col_accent.alpha( static_cast<std::uint8_t>( 32.0f * hover_anim ) ),
									xdraw::corner_radius{ 0.0f } );
					dl.rect( btn.x, btn.y, btn.w, btn.h,
							 tokens::col_accent.alpha( static_cast<std::uint8_t>( 160.0f * hover_anim ) ),
							 xdraw::corner_radius{ 0.0f }, 1.0f );
				}
				else if ( this->m_theme_preset == 5 )
				{
					dl.rect_filled( btn.x, btn.y, btn.w, btn.h,
									xdraw::color{ 28, 28, 28, static_cast<std::uint8_t>( 220.0f * hover_anim ) },
									xdraw::corner_radius{ 0.0f } );
					dl.rect( btn.x, btn.y, btn.w, btn.h,
							 xdraw::color{ 52, 52, 52, static_cast<std::uint8_t>( 180.0f * hover_anim ) },
							 xdraw::corner_radius{ 0.0f }, 1.0f );
				}
				else
				{
					const float hr = btn.h * 0.5f;
					dl.rect_filled( btn.x, btn.y, btn.w, btn.h,
									tokens::col_elevated.alpha( static_cast<std::uint8_t>( 115.0f * hover_anim ) ),
									xdraw::corner_radius{ hr } );
					dl.rect( btn.x, btn.y, btn.w, btn.h,
							 tokens::col_accent.alpha( static_cast<std::uint8_t>( 65.0f * hover_anim ) ),
							 xdraw::corner_radius{ hr }, 1.0f );
				}
			}

			auto fg_col = xui::lerp( tokens::col_text_dim.alpha( st.tui_mode ? 210 : 170 ), tokens::col_text, hover_anim * 0.85f );
			if ( is_active )
			{
				fg_col = st.tui_mode
							 ? xui::lerp( fg_col, st.checkbox_mark_icon, active_anim )
							 : xui::lerp( fg_col, tokens::col_text, active_anim );
			}

			if ( !icons )
			{
				dl.text( std::floor( btn.x + ( btn.w - tw ) * 0.5f ), std::floor( btn.y + ( btn.h - th ) * 0.5f ), label, fg_col );
			}
			else
			{
				const auto icon_gap = 5.0f;
				const auto content_w = iw + icon_gap + tw;
				const auto icon_x = btn.x + std::floor( ( btn.w - content_w ) * 0.5f ) + ( skew > 0.0f ? 1.5f : 0.0f );
				const auto icon_y = btn.y + ( btn.h - ih ) * 0.5f;
				dl.image( icon_x, icon_y, iw, ih, tex.resource.get( ), fg_col );
				dl.text( std::floor( icon_x + iw + icon_gap ), std::floor( btn.y + ( btn.h - th ) * 0.5f ), label, fg_col );
			}
		}

		// Right-aligned avatar
		const auto avatar_size = item_h;
		const auto avatar_x = nav_x + w - pad - avatar_size;
		const auto avatar_y = nav_y + pad;

		if ( avatar_x - cur_x >= 100.0f )
		{
			this->draw_theme_swatches( avatar_x, nav_y + nav_h * 0.5f );
		}

		const float avatar_r = ( st.tui_mode || this->m_theme_preset == 5 ) ? 0.0f : ( st.chamfer > 0.0f ? 2.0f : avatar_size * 0.5f );
		this->try_load_user_avatar( );
		if ( const auto& avatar = this->m_textures.user.resource )
		{
			dl.image( std::floor( avatar_x ), std::floor( avatar_y ), avatar_size, avatar_size, avatar.get( ),
					  xdraw::corner_radius{ avatar_r } );
			if ( st.tui_mode || this->m_theme_preset == 3 || this->m_theme_preset == 4 || this->m_theme_preset == 5 )
			{
				dl.rect( std::floor( avatar_x ), std::floor( avatar_y ), avatar_size, avatar_size,
						 this->m_theme_preset == 5 ? xdraw::color{ 10, 10, 10, 255 } : st.child_border,
						 xdraw::corner_radius{ avatar_r }, 1.0f );
			}
		}
		else
		{
			const auto cx = avatar_x + avatar_size * 0.5f;
			dl.rect_filled( avatar_x, avatar_y, avatar_size, avatar_size, tokens::col_elevated,
							xdraw::corner_radius{ avatar_r } );
			dl.circle_filled( cx, avatar_y + avatar_size * 0.34f, avatar_size * 0.11f, tokens::col_text );
			dl.rect_filled( cx - avatar_size * 0.2f, avatar_y + avatar_size * 0.51f, avatar_size * 0.4f,
							avatar_size * 0.23f, tokens::col_text, xdraw::corner_radius{ st.tui_mode ? 0.0f : avatar_size * 0.1f } );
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

	namespace {
		struct theme_tokens {
			xdraw::color bg;
			xdraw::color panel;
			xdraw::color panel_inner;
			xdraw::color text;
			xdraw::color text_dim;
			xdraw::color border;
			xdraw::color separator;
			float rounding;
			xdraw::color shadow_color;
			xdraw::color default_accent;
		};

		constexpr theme_tokens k_themes[ 6 ]{
			// 0: Default — original Obsidian Violet
			{
				.bg = { 8, 8, 13, 255 },
				.panel = { 14, 13, 21, 255 },
				.panel_inner = { 23, 21, 34, 255 },
				.text = { 242, 238, 255, 248 },
				.text_dim = { 176, 162, 228, 132 },
				.border = { 168, 128, 255, 42 },
				.separator = { 168, 128, 255, 30 },
				.rounding = 4.0f,
				.shadow_color = { 4, 4, 8, 160 },
				.default_accent = { 168, 128, 255, 255 },
			},
			// 1: Soft Terminal — authentic Linux TUI (monospace, crisp 1px wireframes, zero blur/glow)
			{
				.bg = { 9, 12, 16, 255 },
				.panel = { 13, 17, 23, 255 },
				.panel_inner = { 19, 25, 34, 255 },
				.text = { 224, 234, 244, 255 },
				.text_dim = { 116, 134, 154, 235 },
				.border = { 52, 68, 86, 215 },
				.separator = { 52, 68, 86, 180 },
				.rounding = 0.0f,
				.shadow_color = { 0, 0, 0, 0 },
				.default_accent = { 94, 232, 154, 255 },
			},
			// 2: Cold Steel — deep titanium-graphite, metallic bevels
			{
				.bg = { 13, 15, 19, 255 },
				.panel = { 20, 24, 30, 255 },
				.panel_inner = { 28, 33, 42, 255 },
				.text = { 234, 240, 248, 252 },
				.text_dim = { 144, 158, 176, 195 },
				.border = { 205, 220, 238, 44 },
				.separator = { 205, 220, 238, 30 },
				.rounding = 6.0f,
				.shadow_color = { 3, 6, 12, 165 },
				.default_accent = { 110, 174, 224, 255 },
			},
			// 3: Ember Dark — forged obsidian-espresso, warm bone-ivory & glowing copper
			{
				.bg = { 12, 10, 9, 255 },
				.panel = { 20, 16, 14, 255 },
				.panel_inner = { 30, 23, 20, 255 },
				.text = { 244, 234, 224, 255 },
				.text_dim = { 164, 148, 136, 210 },
				.border = { 235, 198, 170, 42 },
				.separator = { 235, 198, 170, 28 },
				.rounding = 10.0f,
				.shadow_color = { 10, 5, 3, 175 },
				.default_accent = { 238, 122, 60, 255 },
			},
			// 4: Neon — deep midnight cyber void with razor-sharp glowing neon edges
			{
				.bg = { 7, 8, 16, 255 },
				.panel = { 12, 14, 26, 255 },
				.panel_inner = { 19, 22, 40, 255 },
				.text = { 240, 246, 255, 255 },
				.text_dim = { 148, 160, 186, 205 },
				.border = { 165, 190, 235, 40 },
				.separator = { 165, 190, 235, 28 },
				.rounding = 0.0f,
				.shadow_color = { 2, 3, 10, 190 },
				.default_accent = { 0, 228, 255, 255 },
			},
			// 5: Skeet (GameSense) — authentic dark carbon grey, 6px bevel, rainbow bar & lime green
			{
				.bg = { 23, 23, 23, 255 },
				.panel = { 27, 27, 27, 255 },
				.panel_inner = { 35, 35, 35, 255 },
				.text = { 208, 208, 208, 255 },
				.text_dim = { 140, 140, 140, 255 },
				.border = { 50, 50, 50, 255 },
				.separator = { 46, 46, 46, 255 },
				.rounding = 0.0f,
				.shadow_color = { 0, 0, 0, 210 },
				.default_accent = { 155, 200, 30, 255 },
			},
		};

		xdraw::color clamp_accent_contrast( xdraw::color c )
		{
			const float lum = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
			if ( lum < 72.0f )
			{
				const float boost = ( lum > 1.0f ) ? ( 72.0f / lum ) : 1.0f;
				c.r = static_cast<std::uint8_t>( std::clamp( lum > 1.0f ? c.r * boost : 72.0f, 0.0f, 255.0f ) );
				c.g = static_cast<std::uint8_t>( std::clamp( lum > 1.0f ? c.g * boost : 72.0f, 0.0f, 255.0f ) );
				c.b = static_cast<std::uint8_t>( std::clamp( lum > 1.0f ? c.b * boost : 72.0f, 0.0f, 255.0f ) );
			}
			c.a = 255;
			return c;
		}
		xdraw::color tint_surface( xdraw::color base, xdraw::color accent, float chroma_strength )
		{
			const float lum = 0.2126f * base.r + 0.7152f * base.g + 0.0722f * base.b;
			const float keep = lum * 0.72f;
			return xdraw::color{
				static_cast<std::uint8_t>( std::clamp( keep + accent.r * chroma_strength, 0.0f, 255.0f ) ),
				static_cast<std::uint8_t>( std::clamp( keep + accent.g * chroma_strength, 0.0f, 255.0f ) ),
				static_cast<std::uint8_t>( std::clamp( keep + accent.b * chroma_strength, 0.0f, 255.0f ) ),
				base.a
			};
		}
	} // namespace

	void menu::draw_theme_swatches( float right_x, float center_y )
	{
		auto& c = xui::ctx( );
		auto& dl = xui::draw::current( );
		for ( int i = 0; i < 6; ++i )
		{
			const float x = std::floor( right_x - 15.f * ( 6 - i ) );
			const bool hovered = !m_search_open && !c.overlay_blocking( ) &&
				c.input.in_rect( { x - 7.f, center_y - 9.f, 14.f, 18.f } );
			const auto accent = k_themes[ i ].default_accent;
			if ( i == m_theme_preset ) dl.circle( x, center_y, 6.f, tokens::col_text, 1.f );
			dl.circle_filled( x, center_y, hovered ? 4.5f : 3.5f, accent );
			if ( hovered && c.input.mouse_clicked )
			{
				c.widget_clicked = true;
				settings::g_misc.menu_theme.value = i;
			}
		}
	}

	void menu::apply_theme_preset( int preset )
	{
		this->m_theme_preset = std::clamp( preset, 0, 5 );
		settings::g_misc.menu_theme.value = this->m_theme_preset;

		const auto& t = k_themes[ this->m_theme_preset ];
		const float opacity = std::clamp( settings::g_misc.menu_opacity.value, 0.45f, 1.0f );
		const auto panel_a = static_cast<std::uint8_t>( std::clamp( std::round( opacity * 255.0f ), 114.0f, 255.0f ) );
		const auto inner_a = static_cast<std::uint8_t>( std::clamp( std::round( ( opacity + 0.06f ) * 255.0f ), 128.0f, 255.0f ) );

		if ( !settings::g_misc.menu_accent_custom.value )
		{
			settings::g_misc.menu_accent.value = t.default_accent;
		}
		const auto accent = clamp_accent_contrast( settings::g_misc.menu_accent.value );

		if ( this->m_theme_preset == 5 )
		{
			// Skeet keeps authentic dark neutral carbon surfaces (#171717 / #1B1B1B / #232323)
			tokens::col_accent = accent;
			tokens::col_dark = t.bg.alpha( panel_a );
			tokens::col_text = t.text;
			tokens::col_text_dim = t.text_dim;
			tokens::col_card = t.panel.alpha( panel_a );
			tokens::col_elevated = t.panel_inner.alpha( inner_a );
			this->sync_theme_style( );
			return;
		}

		// Harmonically infuse dark surfaces & dim text with the active accent color so changing
		// accent transforms the entire menu atmosphere while preserving each theme's depth & contrast
		constexpr float k_bg_tint[ 6 ]{ 0.072f, 0.052f, 0.064f, 0.082f, 0.078f, 0.0f };
		constexpr float k_panel_tint[ 6 ]{ 0.105f, 0.078f, 0.094f, 0.118f, 0.112f, 0.0f };
		constexpr float k_inner_tint[ 6 ]{ 0.145f, 0.110f, 0.128f, 0.158f, 0.155f, 0.0f };

		const auto bg_tinted = tint_surface( t.bg, accent, k_bg_tint[ this->m_theme_preset ] );
		const auto panel_tinted = tint_surface( t.panel, accent, k_panel_tint[ this->m_theme_preset ] );
		const auto inner_tinted = tint_surface( t.panel_inner, accent, k_inner_tint[ this->m_theme_preset ] );

		const auto text_tinted = xui::lerp( xdraw::color{ 242, 244, 248, t.text.a }, accent, 0.08f );
		const auto dim_base = xdraw::color{ 168, 174, 184, t.text_dim.a };
		const auto text_dim_tinted = xui::lerp( dim_base, accent, 0.34f );

		tokens::col_accent = accent;
		tokens::col_dark = bg_tinted.alpha( panel_a );
		tokens::col_text = text_tinted;
		tokens::col_text_dim = text_dim_tinted;
		tokens::col_card = panel_tinted.alpha( panel_a );
		tokens::col_elevated = inner_tinted.alpha( inner_a );
		this->sync_theme_style( );
	}

	void menu::sync_theme_style( ) const
	{
		const int preset = std::clamp( this->m_theme_preset, 0, 5 );
		auto& style = xui::ctx( ).style;
		style.theme_mode = preset;
		style.tui_small_font = rendering::g_fonts.mono[ rendering::fonts::size::petite ];

		// Distinct geometry, density & widget feel per theme
		if ( preset == 0 ) // Default: original Obsidian Violet (cohesively chamfered)
		{
			style.rounding = 0.0f;
			style.chamfer = 8.0f;
			style.tui_mode = false;
			style.checkbox_rounding = 0.0f;
			style.button_rounding = 2.0f;
			style.combo_rounding = 2.0f;
			style.keybind_rounding = 2.0f;
			style.popup_rounding = 2.0f;
			style.combo_popup_rounding = 2.0f;
			style.picker_popup_rounding = 2.0f;
			style.text_input_rounding = 2.0f;
			style.color_swatch_rounding = 2.0f;
			style.border_thickness = 1.0f;
			style.checkbox_size = 13.0f;
			style.slider_h = 3.0f;
			style.slider_rounding = 0.0f;
			style.item_spacing_y = 8.0f;
		}
		else if ( preset == 1 ) // Soft Terminal: authentic TUI terminal (0px sharp boxes, [x], block sliders, CRT scanlines)
		{
			style.rounding = 0.0f;
			style.chamfer = 0.0f;
			style.tui_mode = true;
			style.checkbox_rounding = 0.0f;
			style.button_rounding = 0.0f;
			style.combo_rounding = 0.0f;
			style.keybind_rounding = 0.0f;
			style.popup_rounding = 0.0f;
			style.combo_popup_rounding = 0.0f;
			style.picker_popup_rounding = 0.0f;
			style.text_input_rounding = 0.0f;
			style.color_swatch_rounding = 0.0f;
			style.border_thickness = 1.0f;
			style.checkbox_size = 13.0f;
			style.slider_h = 7.0f;
			style.slider_rounding = 0.0f;
			style.item_spacing_y = 7.0f;
		}
		else if ( preset == 2 ) // Cold Steel: razor-sharp machined metal (chamfered 6px)
		{
			style.rounding = 0.0f;
			style.chamfer = 6.0f;
			style.tui_mode = false;
			style.checkbox_rounding = 0.0f;
			style.button_rounding = 1.0f;
			style.combo_rounding = 1.0f;
			style.keybind_rounding = 1.0f;
			style.popup_rounding = 2.0f;
			style.combo_popup_rounding = 2.0f;
			style.picker_popup_rounding = 2.0f;
			style.text_input_rounding = 1.0f;
			style.color_swatch_rounding = 1.0f;
			style.border_thickness = 1.25f;
			style.checkbox_size = 14.0f;
			style.slider_h = 5.0f;
			style.slider_rounding = 0.0f;
			style.item_spacing_y = 8.0f;
		}
		else if ( preset == 3 ) // Ember Dark: plush, rounded, circular checkboxes & pill sliders
		{
			style.rounding = 10.0f;
			style.chamfer = 0.0f;
			style.tui_mode = false;
			style.checkbox_rounding = 6.5f;
			style.button_rounding = 8.0f;
			style.combo_rounding = 8.0f;
			style.keybind_rounding = 7.0f;
			style.popup_rounding = 10.0f;
			style.combo_popup_rounding = 8.0f;
			style.picker_popup_rounding = 10.0f;
			style.text_input_rounding = 8.0f;
			style.color_swatch_rounding = 6.0f;
			style.border_thickness = 1.0f;
			style.checkbox_size = 14.0f;
			style.slider_h = 4.5f;
			style.slider_rounding = 2.5f;
			style.item_spacing_y = 9.0f;
		}
		else if ( preset == 4 ) // Neon: crisp cyber-tactical (big 10px chamfered panels + neon glow)
		{
			style.rounding = 0.0f;
			style.chamfer = 10.0f;
			style.tui_mode = false;
			style.checkbox_rounding = 0.0f;
			style.button_rounding = 2.0f;
			style.combo_rounding = 2.0f;
			style.keybind_rounding = 2.0f;
			style.popup_rounding = 2.0f;
			style.combo_popup_rounding = 2.0f;
			style.picker_popup_rounding = 2.0f;
			style.text_input_rounding = 2.0f;
			style.color_swatch_rounding = 2.0f;
			style.border_thickness = 1.25f;
			style.checkbox_size = 13.5f;
			style.slider_h = 3.5f;
			style.slider_rounding = 0.0f;
			style.item_spacing_y = 8.0f;
		}
		else // 5: Skeet (GameSense) — crisp 0px classic squares, 7px gradient bars, tight layout
		{
			style.rounding = 0.0f;
			style.chamfer = 0.0f;
			style.tui_mode = false;
			style.checkbox_rounding = 0.0f;
			style.button_rounding = 0.0f;
			style.combo_rounding = 0.0f;
			style.keybind_rounding = 0.0f;
			style.popup_rounding = 0.0f;
			style.combo_popup_rounding = 0.0f;
			style.picker_popup_rounding = 0.0f;
			style.text_input_rounding = 0.0f;
			style.color_swatch_rounding = 0.0f;
			style.border_thickness = 1.0f;
			style.checkbox_size = 10.0f;
			style.slider_h = 7.0f;
			style.slider_rounding = 0.0f;
			style.item_spacing_y = 7.0f;
		}

		const auto accent = tokens::col_accent;
		const auto steel_edge = xui::lerp( xdraw::color{ 205, 224, 245, 255 }, accent, 0.35f );
		const auto ember_edge = xui::lerp( xdraw::color{ 235, 198, 170, 255 }, accent, 0.48f );
		const auto tui_edge = xui::lerp( xdraw::color{ 56, 70, 88, 255 }, accent, 0.36f );

		const auto ctrl_border = ( preset == 2 ) ? steel_edge.alpha( 64 )
							   : ( preset == 1 ) ? tui_edge.alpha( 215 )
							   : ( preset == 3 ) ? ember_edge.alpha( 64 )
							   : ( preset == 5 ) ? xdraw::color{ 10, 10, 10, 255 }
												 : accent.alpha( preset == 4 ? 90 : 62 );
		const auto popup_border = ( preset == 2 ) ? steel_edge.alpha( 105 )
								: ( preset == 1 ) ? accent.alpha( 195 )
								: ( preset == 3 ) ? ember_edge.alpha( 96 )
								: ( preset == 5 ) ? xdraw::color{ 10, 10, 10, 255 }
												  : accent.alpha( preset == 4 ? 150 : 100 );
		const std::uint8_t popup_a = ( preset == 1 || preset == 5 ) ? 255 : 246;

		style.window_bg = tokens::col_dark;
		style.window_border = ( preset == 2 ) ? steel_edge.alpha( 82 )
							: ( preset == 1 ) ? tui_edge.alpha( 220 )
							: ( preset == 3 ) ? ember_edge.alpha( 68 )
							: ( preset == 5 ) ? xdraw::color{ 52, 52, 52, 255 }
											  : accent.alpha( preset == 4 ? 160 : 92 );
		style.child_bg = tokens::col_card;
		style.child_border = ( preset == 2 ) ? steel_edge.alpha( 52 )
						   : ( preset == 1 ) ? tui_edge.alpha( 205 )
						   : ( preset == 3 ) ? ember_edge.alpha( 52 )
						   : ( preset == 5 ) ? xdraw::color{ 48, 48, 48, 255 }
											 : accent.alpha( preset == 4 ? 78 : 48 );
		style.checkbox_bg = tokens::col_elevated;
		style.checkbox_border = ( preset == 3 ) ? ember_edge.alpha( 92 )
							  : ( preset == 5 ) ? xdraw::color{ 10, 10, 10, 255 }
												: accent.alpha( 130 );
		style.checkbox_mark = accent;
		style.checkbox_mark_icon = tokens::col_dark.alpha( 255 );
		style.slider_track = ( preset == 3 ) ? tint_surface( xdraw::color{ 42, 32, 27, 225 }, accent, 0.18f )
						   : ( preset == 1 ) ? tui_edge.alpha( 185 )
						   : ( preset == 5 ) ? xdraw::color{ 56, 56, 56, 255 }
											 : accent.alpha( 42 );
		style.slider_fill = accent;
		style.button_bg = tokens::col_elevated;
		style.button_border = ctrl_border;
		style.button_hovered = ( preset == 5 ) ? xdraw::color{ 46, 46, 46, 255 } : accent.alpha( 52 );
		style.button_active = accent;
		style.keybind_bg = tokens::col_elevated;
		style.keybind_border = ctrl_border;
		style.keybind_waiting = accent;
		style.combo_bg = tokens::col_elevated;
		style.combo_border = ctrl_border;
		style.combo_arrow = tokens::col_text_dim;
		style.combo_hovered = ( preset == 5 ) ? xdraw::color{ 44, 44, 44, 255 } : accent.alpha( 46 );
		style.combo_popup_bg = ( preset == 5 ) ? xdraw::color{ 28, 28, 28, 255 } : tokens::col_elevated.alpha( popup_a );
		style.combo_popup_border = popup_border;
		style.combo_popup_item_hovered = ( preset == 5 ) ? xdraw::color{ 20, 20, 20, 255 } : accent.alpha( 60 );
		style.combo_popup_item_selected = ( preset == 5 ) ? xdraw::color{ 22, 22, 22, 255 } : accent.alpha( 46 );
		style.popup_bg = ( preset == 5 ) ? xdraw::color{ 28, 28, 28, 255 } : tokens::col_elevated.alpha( popup_a );
		style.popup_border = popup_border;
		style.picker_bg = tokens::col_elevated;
		style.picker_border = ctrl_border;
		style.picker_popup_bg = ( preset == 5 ) ? xdraw::color{ 28, 28, 28, 255 } : tokens::col_elevated.alpha( popup_a );
		style.picker_popup_border = popup_border;
		style.text_input_bg = tokens::col_elevated;
		style.text_input_border = ctrl_border;
		style.separator = ( preset == 1 ) ? tui_edge.alpha( 175 )
						: ( preset == 3 ) ? ember_edge.alpha( 40 )
						: ( preset == 5 ) ? xdraw::color{ 46, 46, 46, 255 }
										  : accent.alpha( 42 );
		style.text = tokens::col_text;
		style.text_dim = tokens::col_text_dim;
		style.accent = accent;
	}

	void menu::draw_top_bar( float w )
	{
		auto& dl = xui::draw::current( );
		const auto& input = xui::ctx( ).input;

		const float side_pad = ( this->m_theme_preset == 5 ) ? 13.0f : tokens::gap;
		const float top_pad = ( this->m_theme_preset == 5 ) ? 14.0f : tokens::gap;
		const auto content_x = this->m_x + side_pad;
		const auto bar_y = this->m_anim_y + top_pad + tokens::subtab_bar_h + tokens::gap;

		const auto& def = k_subtab_defs[ this->m_tab ];
		const auto subtab_count = def.count;

		const auto inner_pad{ 4.0f };
		const auto subtab_h = tokens::subtab_bar_h - inner_pad * 2.0f;
		const auto util_w = inner_pad + subtab_h + inner_pad;
		const auto search_anim =
			xui::anim::lerp( xui::fnv1a( "menu_topbar_search_anim" ), this->m_search_open ? 1.0f : 0.0f, 18.0f );
		const auto normal_interactive = !this->m_search_open && search_anim <= 0.01f;

		const auto subtabs_w = w - util_w - tokens::gap;
		const auto btn_w = ( subtabs_w - inner_pad * 2.0f ) / static_cast<float>( subtab_count );

		const auto& st = xui::ctx( ).style;
		const float sub_skew = ( this->m_theme_preset == 0 ) ? 7.0f : ( this->m_theme_preset == 4 ? 8.0f : 0.0f );
		if ( st.chamfer > 0.0f )
		{
			const float cut = std::max( 5.0f, st.chamfer * 0.7f );
			detail::draw_chamfered_box( dl, content_x, bar_y, subtabs_w, tokens::subtab_bar_h, cut,
										tokens::col_card, st.child_border, st.border_thickness );
			detail::draw_chamfered_box( dl, content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, cut,
										tokens::col_card, st.child_border, st.border_thickness );
			if ( this->m_theme_preset == 2 )
			{
				dl.line( content_x + cut, bar_y + 1.0f, content_x + subtabs_w - cut, bar_y + 1.0f,
						 xdraw::color{ 225, 238, 252, 72 }, 1.0f );
			}
		}
		else if ( st.tui_mode )
		{
			dl.rect_filled( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, tokens::col_card, xdraw::corner_radius{ 0.0f } );
			dl.rect( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, st.child_border, xdraw::corner_radius{ 0.0f }, 1.0f );
			dl.rect_filled( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, tokens::col_card,
							xdraw::corner_radius{ 0.0f } );
			dl.rect( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, st.child_border,
					 xdraw::corner_radius{ 0.0f }, 1.0f );
		}
		else if ( this->m_theme_preset == 5 )
		{
			const auto bar_bg = xdraw::color{ 16, 16, 16, tokens::col_card.a };
			dl.rect_filled( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, bar_bg, xdraw::corner_radius{ 0.0f } );
			dl.rect( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, xdraw::color{ 10, 10, 10, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
			dl.rect( content_x + 1.0f, bar_y + 1.0f, subtabs_w - 2.0f, tokens::subtab_bar_h - 2.0f, xdraw::color{ 46, 46, 46, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
			dl.rect_filled( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, bar_bg, xdraw::corner_radius{ 0.0f } );
			dl.rect( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, xdraw::color{ 10, 10, 10, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
			dl.rect( content_x + subtabs_w + tokens::gap + 1.0f, bar_y + 1.0f, util_w - 2.0f, tokens::subtab_bar_h - 2.0f, xdraw::color{ 46, 46, 46, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
		}
		else
		{
			const float sr = std::min( st.rounding, tokens::subtab_bar_h * 0.45f );
			dl.rect_filled( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, tokens::col_card, xdraw::corner_radius{ sr } );
			dl.line( content_x + sr, bar_y + 1.0f, content_x + subtabs_w - sr, bar_y + 1.0f,
					 xdraw::color{ 255, 226, 204, 24 }, 1.0f );
			dl.rect( content_x, bar_y, subtabs_w, tokens::subtab_bar_h, st.child_border, xdraw::corner_radius{ sr }, 1.0f );
			dl.rect_filled( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, tokens::col_card,
							xdraw::corner_radius{ sr } );
			dl.rect( content_x + subtabs_w + tokens::gap, bar_y, util_w, tokens::subtab_bar_h, st.child_border,
					 xdraw::corner_radius{ sr }, 1.0f );
		}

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
			const auto pill_x = content_x + this->m_subtab_pill_x;
			const auto px = pill_x + 2.0f;
			const auto pw = btn_w - 4.0f;
			if ( this->m_theme_preset == 1 )
			{
				// Soft Terminal (TUI): solid inverted accent bar
				dl.rect_filled( px, by, pw, subtab_h, tokens::col_accent.alpha( 245 ), xdraw::corner_radius{ 0.0f } );
			}
			else if ( this->m_theme_preset == 2 )
			{
				detail::draw_chamfered_box( dl, px, by, pw, subtab_h, 3.5f,
											xdraw::color{ 205, 224, 245, 24 },
											xdraw::color{ 205, 224, 245, 72 }, 1.0f );
				dl.line( px + 4.0f, by + 1.0f, px + pw - 4.0f, by + 1.0f, tokens::col_accent, 2.0f );
			}
			else if ( this->m_theme_preset == 3 )
			{
				const float pill_r = subtab_h * 0.5f;
				dl.rect_filled( px, by, pw, subtab_h, tokens::col_accent.alpha( 36 ), xdraw::corner_radius{ pill_r } );
				dl.rect( px, by, pw, subtab_h, tokens::col_accent.alpha( 110 ), xdraw::corner_radius{ pill_r }, 1.0f );
				dl.line( px + 14.0f, by + subtab_h - 1.5f, px + pw - 14.0f, by + subtab_h - 1.5f,
						 tokens::col_accent, 2.0f );
				xdraw::get_glow( ).line( px + 14.0f, by + subtab_h - 1.5f, px + pw - 14.0f, by + subtab_h - 1.5f,
										 tokens::col_accent.alpha( 130 ), 3.5f );
			}
			else if ( this->m_theme_preset == 5 )
			{
				dl.rect_filled( px, by, pw, subtab_h, xdraw::color{ 31, 31, 31, 255 }, xdraw::corner_radius{ 0.0f } );
				dl.rect( px, by, pw, subtab_h, xdraw::color{ 54, 54, 54, 255 }, xdraw::corner_radius{ 0.0f }, 1.0f );
				dl.rect_filled( px + 1.0f, by + 1.0f, pw - 2.0f, 2.0f, tokens::col_accent );
			}
			else
			{
				detail::draw_parallelogram( dl, px, by, pw, subtab_h, sub_skew,
											tokens::col_accent.alpha( this->m_theme_preset == 4 ? 40 : 28 ),
											tokens::col_accent.alpha( this->m_theme_preset == 4 ? 165 : 115 ), 1.0f );
				dl.line( px + 0.5f, by + subtab_h - 0.5f, px + pw - sub_skew - 0.5f, by + subtab_h - 0.5f,
						 tokens::col_accent, 2.0f );
				xdraw::get_glow( ).line( px + 0.5f, by + subtab_h - 0.5f, px + pw - sub_skew - 0.5f, by + subtab_h - 0.5f,
										 tokens::col_accent.alpha( this->m_theme_preset == 4 ? 190 : 150 ), 3.0f );
			}
		}

		for ( auto i = 0; i < subtab_count; ++i )
		{
			const auto bx = content_x + inner_pad + btn_w * i;
			const auto btn = xui::rect{ bx, by, btn_w, subtab_h };

			if ( st.tui_mode && i > 0 )
			{
				dl.line( std::floor( bx ), by + 4.0f, std::floor( bx ), by + subtab_h - 4.0f, st.child_border, 1.0f );
			}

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
				const float hx = btn.x + 2.0f;
				const float hw = btn.w - 4.0f;
				if ( sub_skew > 0.0f )
				{
					detail::draw_parallelogram( dl, hx, btn.y, hw, btn.h, sub_skew,
												tokens::col_elevated.alpha( static_cast<std::uint8_t>( 95.0f * hover_anim ) ),
												tokens::col_accent.alpha( static_cast<std::uint8_t>( 45.0f * hover_anim ) ), 1.0f );
				}
				else if ( this->m_theme_preset == 2 )
				{
					detail::draw_chamfered_box( dl, hx, btn.y, hw, btn.h, 3.5f,
												tokens::col_elevated.alpha( static_cast<std::uint8_t>( 95.0f * hover_anim ) ) );
				}
				else if ( this->m_theme_preset == 1 )
				{
					dl.rect_filled( hx, btn.y, hw, btn.h,
									tokens::col_accent.alpha( static_cast<std::uint8_t>( 30.0f * hover_anim ) ),
									xdraw::corner_radius{ 0.0f } );
				}
				else if ( this->m_theme_preset == 5 )
				{
					dl.rect_filled( hx, btn.y, hw, btn.h,
									xdraw::color{ 28, 28, 28, static_cast<std::uint8_t>( 210.0f * hover_anim ) },
									xdraw::corner_radius{ 0.0f } );
				}
				else
				{
					dl.rect_filled( hx, btn.y, hw, btn.h,
									tokens::col_elevated.alpha( static_cast<std::uint8_t>( 105.0f * hover_anim ) ),
									xdraw::corner_radius{ btn.h * 0.5f } );
				}
			}

			const auto caption = xui::truncate( def.names[ i ], btn.w - 12.f - sub_skew );
			const auto [ tw, th ] = xdraw::measure_text( caption );
			const auto tx = std::floor( btn.x + ( btn.w - tw ) * 0.5f );
			const auto ty = std::floor( btn.y + ( btn.h - th ) * 0.5f );

			auto text_col = st.tui_mode
								? xui::lerp( tokens::col_text_dim, st.checkbox_mark_icon, active_anim )
							: ( this->m_theme_preset == 5 )
								? xui::lerp( tokens::col_text_dim, tokens::col_accent, active_anim )
								: xui::lerp( tokens::col_text_dim, tokens::col_text, active_anim );
			if ( !is_active )
			{
				text_col = xui::lerp( text_col, tokens::col_text, hover_anim * 0.7f );
			}
			dl.text( tx, ty, caption, text_col );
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
				const auto hbg = st.tui_mode
									 ? tokens::col_accent.alpha( static_cast<std::uint8_t>( 220.0f * hover_anim ) )
									 : tokens::col_elevated.alpha( static_cast<std::uint8_t>( 140.0f * hover_anim ) );
				if ( st.chamfer > 0.0f )
				{
					detail::draw_chamfered_box( dl, bx, by, subtab_h, subtab_h, 3.5f, hbg );
				}
				else
				{
					dl.rect_filled( bx, by, subtab_h, subtab_h, hbg,
									xdraw::corner_radius{ ( st.tui_mode || this->m_theme_preset == 5 ) ? 0.0f : subtab_h * 0.5f } );
				}
			}

			if ( st.tui_mode )
			{
				const auto [ sw, sh ] = xdraw::measure_text( "/" );
				const auto scol = xui::lerp( tokens::col_accent, st.checkbox_mark_icon, hover_anim );
				dl.text( std::floor( bx + ( subtab_h - sw ) * 0.5f ), std::floor( by + ( subtab_h - sh ) * 0.5f ), "/", scol );
			}
			else if ( this->m_textures.search.resource )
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
				xui::ctx( ).active_text_input = xui::make_id( "##menu_search_input" );
				xui::ctx( ).active_text_input_seen = true;
				xui::ctx( ).child_scroll_cache.erase( xui::make_id( "##menu_search_results" ) );
				this->m_search_query.clear( );
				this->rebuild_search_index( );
				return;
			}
		}

		if ( this->m_search_open && xui::ctx( ).active_text_input == xui::make_id( "##menu_search_input" ) )
			xui::ctx( ).active_text_input_seen = true;
		if ( search_anim > 0.01f )
		{
			const auto t = search_anim * search_anim * ( 3.0f - 2.0f * search_anim );
			const auto panel_w = std::lerp( util_w, w, t );
			const auto panel_x = content_x + w - panel_w;
			const auto panel_y = bar_y;
			const auto panel_h = tokens::subtab_bar_h;
			const auto panel_alpha = static_cast<std::uint8_t>( std::clamp( st.tui_mode ? 255.0f : ( 210.0f + 42.0f * t ), 0.0f, 255.0f ) );

			xui::draw::themed_panel( dl, panel_x, panel_y, panel_w, panel_h,
									 tokens::col_elevated.alpha( panel_alpha ),
									 tokens::col_accent.alpha( static_cast<std::uint8_t>( 140.0f * t ) ),
									 st, 0.7f, true, static_cast<std::uint8_t>( 135.0f * t ) );

			const auto close_w = subtab_h;
			const auto close_x = panel_x + panel_w - inner_pad - close_w;
			const auto close_y = bar_y + ( tokens::subtab_bar_h - subtab_h ) * 0.5f;
			const auto close_rect = xui::rect{ close_x, close_y, close_w, subtab_h };
			const auto close_hovered = input.in_rect( close_rect );
			const auto close_anim =
				xui::anim::lerp( xui::fnv1a( "menu_search_close" ), close_hovered ? 1.0f : 0.0f, 14.0f );
			const auto close_bg = xui::lerp( tokens::col_card.alpha( 0 ), tokens::col_accent.alpha( 80 ), close_anim );

			if ( this->m_search_open && panel_w > util_w + 24.0f )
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
					if ( xui::text_input( "##menu_search_input", this->m_search_query, 96, "Search settings..." ) )
						xui::ctx( ).child_scroll_cache.erase( xui::make_id( "##menu_search_results" ) );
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

			if ( this->m_search_open && close_hovered && input.mouse_clicked )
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
