#include <core/features/misc/hud.hpp>
#include <core/features/misc/camera.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/legit.hpp>
#include <utilities/animation.hpp>
#include <map>
#include <core/settings.hpp>
#include <core/rendering/rendering.hpp>
#include <external/xdraw/xui/xui.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/hitboxes.hpp>
#include <core/systems/events.hpp>
#include <core/systems/commands.hpp>
#include <core/features/esp/visuals.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/memory/memory.hpp>
#include <cmath>
#include <ctime>
#include <numbers>
#include <atomic>
#include <mutex>
#include <thread>
#include <dbus/dbus.h>
namespace velocity::game {
	namespace {
		hud game_hud;
		std::shared_ptr<xdraw::texture> watermark_logo, keybind_icon;
		std::chrono::steady_clock::time_point last_keybind_time{};

		void draw_themed_hud_box( xdraw::draw_list& dl, float x, float y, float w, float h, const xui::style& s, float alpha_mult = 1.0f )
		{
			const auto scale_a = [&]( xdraw::color c ) {
				c.a = static_cast<std::uint8_t>( std::clamp( c.a * alpha_mult, 0.0f, 255.0f ) );
				return c;
			};
			const auto bg = scale_a( s.window_bg );
			const auto border = scale_a( s.window_border.a > 0 ? s.window_border : s.accent.alpha( 75 ) );
			const auto accent = scale_a( s.accent );

			if ( s.theme_mode == 5 ) // Skeet: iconic multi-border dark bezel + 2px top rainbow bar
			{
				const auto a = bg.a;
				dl.rect_filled( x, y, w, h, xdraw::color{ 23, 23, 23, a }, xdraw::corner_radius{ 0.0f } );
				dl.rect( x, y, w, h, xdraw::color{ 10, 10, 10, a }, xdraw::corner_radius{ 0.0f }, 1.0f );
				if ( w > 6.0f && h > 6.0f )
				{
					dl.rect( x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, xdraw::color{ 58, 58, 58, a }, xdraw::corner_radius{ 0.0f }, 1.0f );
					dl.rect( x + 2.0f, y + 2.0f, w - 4.0f, h - 4.0f, xdraw::color{ 36, 36, 36, a }, xdraw::corner_radius{ 0.0f }, 1.0f );
					dl.rect( x + 3.0f, y + 3.0f, w - 6.0f, h - 6.0f, xdraw::color{ 10, 10, 10, a }, xdraw::corner_radius{ 0.0f }, 1.0f );
					xui::draw::skeet_rainbow_bar( dl, x + 4.0f, y + 4.0f, w - 8.0f, 2.0f, a );
				}
				return;
			}

			if ( s.chamfer > 0.0f )
			{
				const float cut = std::clamp( s.chamfer * 0.65f, 4.0f, std::min( w, h ) * 0.42f );
				const float pts[ 16 ]{
					x + cut,     y,
					x + w - cut, y,
					x + w,       y + cut,
					x + w,       y + h - cut,
					x + w - cut, y + h,
					x + cut,     y + h,
					x,           y + h - cut,
					x,           y + cut
				};
				dl.convex_filled( pts, bg );
				if ( s.theme_mode == 2 ) // Cold Steel: brushed top sheen (inset inside chamfer) + specular bevel + 4 rivets
				{
					dl.rect_filled_gradient( x + cut, y + 1.0f, std::max( 1.0f, w - cut * 2.0f ), std::min( h - 2.0f, 28.0f ),
											 scale_a( { 215, 232, 250, 18 } ), scale_a( { 215, 232, 250, 18 } ),
											 scale_a( { 215, 232, 250, 0 } ), scale_a( { 215, 232, 250, 0 } ) );
					dl.line( x + cut, y + 1.0f, x + w - cut, y + 1.0f, scale_a( { 225, 238, 252, 85 } ), 1.0f );
					const auto rv = scale_a( { 205, 224, 245, 95 } );
					dl.rect_filled( x + cut + 1.0f, y + 3.0f, 1.5f, 1.5f, rv );
					dl.rect_filled( x + w - cut - 2.5f, y + 3.0f, 1.5f, 1.5f, rv );
					dl.rect_filled( x + cut + 1.0f, y + h - 4.5f, 1.5f, 1.5f, rv );
					dl.rect_filled( x + w - cut - 2.5f, y + h - 4.5f, 1.5f, 1.5f, rv );
				}
				else if ( s.theme_mode == 4 ) // Neon: outer glow polyline + hot top beam + diagonal corner slashes
				{
					xdraw::get_glow( ).polyline( pts, accent.alpha( static_cast<std::uint8_t>( 78.0f * alpha_mult ) ), true, 3.2f );
					dl.line( x + cut, y + 1.0f, x + w - cut, y + 1.0f, accent, 1.5f );
					xdraw::get_glow( ).line( x + cut, y + 1.0f, x + w - cut, y + 1.0f, accent.alpha( static_cast<std::uint8_t>( 150.0f * alpha_mult ) ), 3.0f );
					dl.line( x + 0.5f, y + cut, x + cut, y + 0.5f, accent, 1.6f );
					dl.line( x + w - cut, y + h - 0.5f, x + w - 0.5f, y + h - cut, accent, 1.6f );
				}
				else // Default: Obsidian Violet top accent beam
				{
					dl.line( x + cut, y + 1.0f, x + w - cut, y + 1.0f, accent, 1.5f );
				}
				dl.polyline( pts, border, true, 1.0f );
				return;
			}

			const float r = s.tui_mode ? 0.0f : std::min( s.rounding, 9.0f );
			dl.rect_filled( x, y, w, h, bg, xdraw::corner_radius{ r } );
			if ( s.theme_mode == 3 ) // Ember Dark: warm bottom ember glow cleanly rounded + warm top rim
			{
				const float gh = std::min( h * 0.55f, 34.0f );
				const float cr = std::max( 0.0f, r - 1.0f );
				dl.rect_filled_gradient( x + 1.0f, y + h - gh, w - 2.0f, gh - 1.0f,
										 accent.alpha( 0 ), accent.alpha( 0 ),
										 scale_a( accent.alpha( 22 ) ), scale_a( accent.alpha( 15 ) ),
										 xdraw::corner_radius{ 0.0f, 0.0f, cr, cr } );
				dl.line( x + r, y + 1.0f, x + w - r, y + 1.0f, scale_a( { 255, 226, 204, 34 } ), 1.0f );
			}
			dl.rect( x, y, w, h, border, xdraw::corner_radius{ r }, 1.0f );
			if ( s.tui_mode ) // Soft Terminal (TUI): crisp 1px terminal box corner joints
			{
				const float cl = std::min( 6.0f, std::min( w, h ) * 0.35f );
				const auto cc = accent.alpha( static_cast<std::uint8_t>( 225.0f * alpha_mult ) );
				dl.line( x, y, x + cl, y, cc, 1.0f );
				dl.line( x, y, x, y + cl, cc, 1.0f );
				dl.line( x + w - cl, y, x + w, y, cc, 1.0f );
				dl.line( x + w, y, x + w, y + cl, cc, 1.0f );
				dl.line( x, y + h - cl, x, y + h, cc, 1.0f );
				dl.line( x, y + h, x + cl, y + h, cc, 1.0f );
				dl.line( x + w, y + h - cl, x + w, y + h, cc, 1.0f );
				dl.line( x + w - cl, y + h, x + w, y + h, cc, 1.0f );
			}
		}

		// Native Linux MPRIS D-Bus Spotify / Media Player Poller (zero forks, background thread)
		namespace spotify_mpris {
			struct track_snapshot {
				bool active{ false };
				bool playing{ false };
				std::string title;
				std::string artist;
				std::string player_name;
				std::int64_t length_us{ 0 };
				std::int64_t position_us{ 0 };
				std::chrono::steady_clock::time_point sampled_at{};
			};

			std::mutex g_mtx;
			track_snapshot g_snap;
			std::atomic<int> g_pending_cmd{ 0 }; // 1=Prev, 2=PlayPause, 3=Next
			std::atomic<bool> g_want_poll{ false };
			std::atomic<bool> g_thread_started{ false };

			std::string find_mpris_service( DBusConnection* conn )
			{
				DBusMessage* msg = dbus_message_new_method_call(
					"org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames" );
				if ( !msg ) return {};
				DBusError err;
				dbus_error_init( &err );
				DBusMessage* reply = dbus_connection_send_with_reply_and_block( conn, msg, 180, &err );
				dbus_message_unref( msg );
				if ( dbus_error_is_set( &err ) ) dbus_error_free( &err );
				if ( !reply ) return {};

				std::string best;
				DBusMessageIter it, arr;
				if ( dbus_message_iter_init( reply, &it ) && dbus_message_iter_get_arg_type( &it ) == DBUS_TYPE_ARRAY )
				{
					dbus_message_iter_recurse( &it, &arr );
					while ( dbus_message_iter_get_arg_type( &arr ) == DBUS_TYPE_STRING )
					{
						const char* name = nullptr;
						dbus_message_iter_get_basic( &arr, &name );
						if ( name && std::strncmp( name, "org.mpris.MediaPlayer2.", 23 ) == 0 )
						{
							std::string s( name );
							if ( s.find( "spotify" ) != std::string::npos )
							{
								best = s;
								break;
							}
							if ( best.empty( ) ) best = s;
						}
						dbus_message_iter_next( &arr );
					}
				}
				dbus_message_unref( reply );
				return best;
			}

			DBusMessage* get_prop( DBusConnection* conn, const std::string& svc, const char* prop )
			{
				DBusMessage* msg = dbus_message_new_method_call(
					svc.c_str( ), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "Get" );
				if ( !msg ) return nullptr;
				const char* iface = "org.mpris.MediaPlayer2.Player";
				dbus_message_append_args( msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID );
				DBusError err;
				dbus_error_init( &err );
				DBusMessage* reply = dbus_connection_send_with_reply_and_block( conn, msg, 180, &err );
				dbus_message_unref( msg );
				if ( dbus_error_is_set( &err ) ) dbus_error_free( &err );
				return reply;
			}

			void send_player_cmd( DBusConnection* conn, const std::string& svc, const char* method )
			{
				DBusMessage* msg = dbus_message_new_method_call(
					svc.c_str( ), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", method );
				if ( !msg ) return;
				dbus_connection_send( conn, msg, nullptr );
				dbus_connection_flush( conn );
				dbus_message_unref( msg );
			}

			void worker_loop( )
			{
				DBusConnection* conn = nullptr;
				std::string active_svc;
				while ( true )
				{
					if ( !g_want_poll.load( std::memory_order_acquire ) )
					{
						std::this_thread::sleep_for( std::chrono::milliseconds( 250 ) );
						continue;
					}
					if ( !conn )
					{
						DBusError err;
						dbus_error_init( &err );
						conn = dbus_bus_get_private( DBUS_BUS_SESSION, &err );
						if ( dbus_error_is_set( &err ) ) dbus_error_free( &err );
						if ( conn ) dbus_connection_set_exit_on_disconnect( conn, FALSE );
					}
					if ( !conn )
					{
						std::this_thread::sleep_for( std::chrono::milliseconds( 1000 ) );
						continue;
					}

					const int cmd = g_pending_cmd.exchange( 0, std::memory_order_acq_rel );
					if ( cmd > 0 && !active_svc.empty( ) )
					{
						const char* method = ( cmd == 1 ) ? "Previous" : ( cmd == 2 ? "PlayPause" : "Next" );
						send_player_cmd( conn, active_svc, method );
					}

					active_svc = find_mpris_service( conn );
					track_snapshot snap{};
					snap.sampled_at = std::chrono::steady_clock::now( );
					if ( !active_svc.empty( ) )
					{
						snap.player_name = active_svc.size( ) > 23 ? active_svc.substr( 23 ) : active_svc;
						if ( auto* rep = get_prop( conn, active_svc, "PlaybackStatus" ) )
						{
							DBusMessageIter it, var;
							if ( dbus_message_iter_init( rep, &it ) && dbus_message_iter_get_arg_type( &it ) == DBUS_TYPE_VARIANT )
							{
								dbus_message_iter_recurse( &it, &var );
								if ( dbus_message_iter_get_arg_type( &var ) == DBUS_TYPE_STRING )
								{
									const char* st = nullptr;
									dbus_message_iter_get_basic( &var, &st );
									if ( st )
									{
										snap.playing = ( std::strcmp( st, "Playing" ) == 0 );
										snap.active = ( std::strcmp( st, "Stopped" ) != 0 );
									}
								}
							}
							dbus_message_unref( rep );
						}
						if ( auto* rep = get_prop( conn, active_svc, "Position" ) )
						{
							DBusMessageIter it, var;
							if ( dbus_message_iter_init( rep, &it ) && dbus_message_iter_get_arg_type( &it ) == DBUS_TYPE_VARIANT )
							{
								dbus_message_iter_recurse( &it, &var );
								if ( dbus_message_iter_get_arg_type( &var ) == DBUS_TYPE_INT64 )
								{
									dbus_int64_t pos = 0;
									dbus_message_iter_get_basic( &var, &pos );
									snap.position_us = pos;
								}
							}
							dbus_message_unref( rep );
						}
						if ( auto* rep = get_prop( conn, active_svc, "Metadata" ) )
						{
							DBusMessageIter it, var, dict;
							if ( dbus_message_iter_init( rep, &it ) && dbus_message_iter_get_arg_type( &it ) == DBUS_TYPE_VARIANT )
							{
								dbus_message_iter_recurse( &it, &var );
								if ( dbus_message_iter_get_arg_type( &var ) == DBUS_TYPE_ARRAY )
								{
									dbus_message_iter_recurse( &var, &dict );
									while ( dbus_message_iter_get_arg_type( &dict ) == DBUS_TYPE_DICT_ENTRY )
									{
										DBusMessageIter entry, val;
										dbus_message_iter_recurse( &dict, &entry );
										const char* key = nullptr;
										if ( dbus_message_iter_get_arg_type( &entry ) == DBUS_TYPE_STRING )
										{
											dbus_message_iter_get_basic( &entry, &key );
										}
										if ( key && dbus_message_iter_next( &entry ) &&
											 dbus_message_iter_get_arg_type( &entry ) == DBUS_TYPE_VARIANT )
										{
											dbus_message_iter_recurse( &entry, &val );
											const int vt = dbus_message_iter_get_arg_type( &val );
											if ( std::strcmp( key, "xesam:title" ) == 0 && vt == DBUS_TYPE_STRING )
											{
												const char* s = nullptr;
												dbus_message_iter_get_basic( &val, &s );
												if ( s ) snap.title = s;
											}
											else if ( std::strcmp( key, "xesam:artist" ) == 0 && vt == DBUS_TYPE_ARRAY )
											{
												DBusMessageIter a_it;
												dbus_message_iter_recurse( &val, &a_it );
												while ( dbus_message_iter_get_arg_type( &a_it ) == DBUS_TYPE_STRING )
												{
													const char* a = nullptr;
													dbus_message_iter_get_basic( &a_it, &a );
													if ( a && *a )
													{
														if ( !snap.artist.empty( ) ) snap.artist += ", ";
														snap.artist += a;
													}
													dbus_message_iter_next( &a_it );
												}
											}
											else if ( std::strcmp( key, "mpris:length" ) == 0 )
											{
												if ( vt == DBUS_TYPE_INT64 )
												{
													dbus_int64_t l = 0;
													dbus_message_iter_get_basic( &val, &l );
													snap.length_us = l;
												}
												else if ( vt == DBUS_TYPE_UINT64 )
												{
													dbus_uint64_t l = 0;
													dbus_message_iter_get_basic( &val, &l );
													snap.length_us = static_cast<std::int64_t>( l );
												}
											}
										}
										dbus_message_iter_next( &dict );
									}
								}
							}
							dbus_message_unref( rep );
						}
						if ( !snap.title.empty( ) ) snap.active = true;
					}
					{
						std::lock_guard lock( g_mtx );
						g_snap = std::move( snap );
					}
					std::this_thread::sleep_for( std::chrono::milliseconds( 450 ) );
				}
			}

			void ensure_started( )
			{
				g_want_poll.store( true, std::memory_order_release );
				bool expected = false;
				if ( g_thread_started.compare_exchange_strong( expected, true ) )
				{
					std::thread( worker_loop ).detach( );
				}
			}

			track_snapshot snapshot( )
			{
				std::lock_guard lock( g_mtx );
				return g_snap;
			}
		} // namespace spotify_mpris

		const settings::combat::legitbot::weapon_group* legit_fov_group( const local_player& local )
		{
			const auto& legit = settings::g_combat.m_legitbot;
			if ( !legit.enabled.value || !local.alive( ) || local.in_cinematic || local.in_freezetime )
				return nullptr;

			const auto* layout = current_player_bindings( );
			const auto type_offset = combat_offset( { "CCSWeaponBaseVData", "m_WeaponType" } );
			const auto entities = runtime_entities( );
			if ( !layout || !type_offset || !entities ) return nullptr;
			const auto pawn = entities->by_handle( local.pawn_handle );
			if ( !pawn || memory::safe_read<std::uintptr_t>( pawn->object ) != layout->pawn_vtable )
				return nullptr;
			const auto services = memory::safe_read<std::uintptr_t>( pawn->object + layout->weapon_services ).value_or( 0 );
			if ( !services ) return nullptr;
			const auto handle = memory::safe_read<std::uint32_t>( services + layout->active_weapon );
			const auto weapon = handle ? entities->by_handle( *handle ) : std::nullopt;
			const auto data = weapon ? memory::safe_read<std::uintptr_t>( weapon->object + layout->vdata ).value_or( 0 ) : 0;
			if ( !data ) return nullptr;
			const auto type = memory::safe_read<std::uint32_t>( data + type_offset ).value_or( 0 );
			if ( type < cstypes::weapon_type::pistol || type > cstypes::weapon_type::lmg ) return nullptr;
			const auto& group = legit.get_group( type );
			return group.visualize_fov.value && group.fov_color.value.a && std::isfinite( group.fov.value ) ? &group : nullptr;
		}

		std::optional<float> legit_fov_radius( const camera_frame& camera, float degrees, int width )
		{
			if ( !camera.valid || !std::isfinite( degrees ) || width <= 0 )
			{
				return { };
			}

			const auto& matrix = camera.matrix;
			const auto horizontal = std::hypot( matrix[ 0 ][ 0 ], matrix[ 0 ][ 1 ], matrix[ 0 ][ 2 ] );
			const auto depth = std::hypot( matrix[ 3 ][ 0 ], matrix[ 3 ][ 1 ], matrix[ 3 ][ 2 ] );
			if ( !std::isfinite( horizontal ) || !std::isfinite( depth ) || horizontal <= 0.f || depth <= .001f )
			{
				return { };
			}
			const auto angle = math::helpers::deg_to_rad( std::clamp( degrees, .5f, 30.f ) );
			const auto radius = width * .5f * std::tan( angle ) * horizontal / depth;

			return std::isfinite( radius ) ? std::optional{ radius } : std::nullopt;
		}

		void draw_legit_fov( xdraw::draw_list& list, const local_player& local )
		{
			const auto* group = legit_fov_group( local );
			if ( !group ) return;
			const auto [ width, height ] = xdraw::viewport_size( );
			const auto radius = legit_fov_radius( visual_camera, group->fov.value, width );
			if ( !radius || height <= 0 )
			{
				return;
			}

			float cx = width * .5f;
			float cy = height * .5f;
			if ( group->dynamic_fov.value )
			{
				const auto punch = features::combat::legit_recoil_camera( local.identity( ) );
				if ( std::isfinite( punch.x ) && std::isfinite( punch.y ) )
				{
					const auto px_per_deg = legit_fov_radius( visual_camera, 1.f, width ).value_or( 0.f );
					cx -= punch.y * px_per_deg;
					cy += punch.x * px_per_deg;
				}
			}

			list.circle( cx, cy, *radius, group->fov_color.value, 1.5f, 64 );

			if ( group->draw_silent_fov.value && group->silent_aim.value && group->silent_fov.value > 0.1f )
			{
				if ( const auto s_rad = legit_fov_radius( visual_camera, group->silent_fov.value, width ) )
				{
					const auto c = group->fov_color.value;
					const auto sa = static_cast<std::uint8_t>( std::min( 255, int( c.a ) * 3 / 4 ) );
					list.circle( cx, cy, *s_rad, xdraw::color{ c.r, c.g, c.b, sa }, 1.0f, 48 );
				}
			}
		}

		bool have_active_binds( )
		{
			for ( const auto* setting : xui::binds::all( ) )
				if ( setting && setting->bind.key && setting->bind.active ) return true;
			return false;
		}
		void draw_keybinds( xdraw::draw_list& draw_list )
	{
		struct row_anim_t
		{
			animation::fade alpha;
			animation::spring offset_y;
			bool active_this_frame{ false };
		};

		static std::map<std::string, row_anim_t> row_states;
		static animation::fade container_alpha;
		static animation::spring smoothed_base_y;

		const auto [screen_w, screen_h] = xdraw::viewport_size( );
		const auto& s = xui::ctx( ).style;

		constexpr auto margin{ 10.0f };
		constexpr auto row_spacing{ 3.0f };
		constexpr auto row_h{ 21.0f };
		constexpr auto header_h{ 24.0f };
		constexpr auto r{ 8.0f };
		const auto inner_r = ( s.tui_mode || s.theme_mode == 5 ) ? 0.0f : ( s.chamfer > 0.0f ? 2.0f : 5.0f );
		constexpr auto inner_pad{ 2.0f };
		constexpr auto text_pad_x{ 8.0f };
		constexpr auto text_nudge{ 0.5f };
		constexpr auto icon_size{ 20.0f };
		constexpr auto icon_inner_pad{ 4.0f };

		struct bind_entry
		{
			const char* name;
			char value[ 32 ];
			bool has_value_pill;
			xui::bind_mode mode;
		};

		bind_entry entries[ 32 ]{};
		auto count{ 0 };

		const auto& ctx = features::combat::g_shared.ctx( );
		const auto has_weapon = ctx.valid && ctx.weapon_type >= cstypes::weapon_type::pistol && ctx.weapon_type <= cstypes::weapon_type::lmg;

		for ( const auto setting : xui::binds::all( ) )
		{
			if ( !setting || setting->bind.key == 0 || !setting->bind.active || count >= 32 )
			{
				continue;
			}

			auto is_rage_group{ false };
			for ( auto i = 0u; i < settings::combat::ragebot::k_group_count; ++i )
			{
				const auto& g = settings::g_combat.m_ragebot.groups[ i ];
				if ( setting == &g.min_damage_override || setting == &g.hitchance_override || setting == &g.force_shot || setting == &g.force_shot_air || setting == &g.body_aim || setting == &g.silent || setting == &g.no_spread )
				{
					is_rage_group = true;
					break;
				}
			}

			if ( is_rage_group )
			{
				if ( !settings::g_combat.m_ragebot.enabled || !has_weapon )
				{
					continue;
				}

				const auto active_group = &settings::g_combat.m_ragebot.get_group( ctx.weapon_type );
				auto is_active{ false };

				for ( auto i = 0u; i < settings::combat::ragebot::k_group_count; ++i )
				{
					const auto& g = settings::g_combat.m_ragebot.groups[ i ];
					if ( &g == active_group )
					{
						if ( setting == &g.min_damage_override || setting == &g.hitchance_override || setting == &g.force_shot || setting == &g.force_shot_air || setting == &g.body_aim )
						{
							is_active = true;
						}
						break;
					}
				}

				if ( !is_active )
				{
					continue;
				}

				auto& e = entries[ count++ ];
				e.name = setting == &active_group->force_shot ? "force shot" : setting->name.c_str( );
				e.mode = setting->bind.mode;

				if ( setting == &active_group->min_damage_override )
				{
					std::snprintf( e.value, sizeof( e.value ), "%d", active_group->min_damage_override_value.value );
					e.has_value_pill = true;
				}
				else if ( setting == &active_group->hitchance_override )
				{
					std::snprintf( e.value, sizeof( e.value ), "%d%%", active_group->hitchance_override_value.value );
					e.has_value_pill = true;
				}
				else
				{
					e.value[ 0 ] = '\0';
					e.has_value_pill = false;
				}
				continue;
			}

			auto is_legit_group{ false };
			for ( auto i = 0u; i < settings::combat::legitbot::k_group_count; ++i )
			{
				const auto& g = settings::g_combat.m_legitbot.groups[ i ];
				if ( setting == &g.aimbot || setting == &g.silent_aim || setting == &g.rcs || setting == &g.standalone_rcs || setting == &g.triggerbot || setting == &g.autowall || setting == &g.visualize_fov || setting == &g.trigger_head_only || setting == &g.trigger_autostop || setting == &g.anti_preaim )
				{
					is_legit_group = true;
					break;
				}
			}

			if ( is_legit_group )
			{
				if ( !settings::g_combat.m_legitbot.enabled.value || !has_weapon )
				{
					continue;
				}

				const auto* active_group = &settings::g_combat.m_legitbot.get_group( ctx.weapon_type );
				auto is_active{ false };

				for ( auto i = 0u; i < settings::combat::legitbot::k_group_count; ++i )
				{
					if ( &settings::g_combat.m_legitbot.groups[ i ] == active_group )
					{
						const auto& g = settings::g_combat.m_legitbot.groups[ i ];
						if ( setting == &g.aimbot || setting == &g.silent_aim || setting == &g.rcs || setting == &g.standalone_rcs || setting == &g.triggerbot || setting == &g.autowall || setting == &g.visualize_fov || setting == &g.trigger_head_only || setting == &g.trigger_autostop || setting == &g.anti_preaim )
						{
							is_active = true;
						}
						break;
					}
				}

				if ( !is_active )
				{
					continue;
				}

				auto& e = entries[ count++ ];
				e.name = setting == &active_group->rcs ? "rcs" : setting == &active_group->standalone_rcs ? "standalone rcs" : setting->name.c_str( );
				e.mode = setting->bind.mode;
				e.value[ 0 ] = '\0';
				e.has_value_pill = false;
				continue;
			}

			if ( setting == &settings::g_combat.m_antiaim.enabled || setting == &settings::g_combat.m_antiaim.manual_left || setting == &settings::g_combat.m_antiaim.manual_right || setting == &settings::g_combat.m_antiaim.hide_shots || setting == &settings::g_combat.m_antiaim.avoid_backstab || setting == &settings::g_combat.m_antiaim.direction_indicator )
			{
				if ( !settings::g_combat.m_antiaim.enabled.value )
				{
					continue;
				}
			}

			auto& e = entries[ count++ ];
			e.name = setting->name.c_str( );
			e.mode = setting->bind.mode;
			e.value[ 0 ] = '\0';
			e.has_value_pill = false;
		}

		if ( count > 0 )
		{
			last_keybind_time = std::chrono::steady_clock::now( );
			container_alpha.fade_in( 0.2f );
		}
		else
			container_alpha.fade_out( 0.2f );

		container_alpha.update( );
		if ( !container_alpha.visible( ) )
			return;

		const auto master_alpha = container_alpha.alpha( );
		const auto total_h = header_h + row_spacing + ( static_cast< float >( count ) * ( row_h + row_spacing ) );
		const auto target_base_y = ( static_cast< float >( screen_h ) * 0.5f ) - ( total_h * 0.5f );

		smoothed_base_y.set_target( target_base_y );
		smoothed_base_y.update( );

		const auto base_ry = smoothed_base_y.value( );
		const auto x = margin;

		static auto icon_w_px = 0, icon_h_px = 0;
		if ( !keybind_icon ) keybind_icon = xdraw::load_svg( R"(<svg width="12" height="12" viewBox="0 0 12 12" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M2.78571 4.07143C2.53142 4.07143 2.28285 3.99602 2.07141 3.85475C1.85998 3.71347 1.69518 3.51267 1.59787 3.27774C1.50056 3.0428 1.4751 2.78429 1.52471 2.53488C1.57431 2.28548 1.69677 2.05639 1.87658 1.87658C2.05639 1.69677 2.28548 1.57431 2.53488 1.52471C2.78429 1.4751 3.0428 1.50056 3.27774 1.59787C3.51267 1.69518 3.71347 1.85998 3.85475 2.07141C3.99602 2.28285 4.07143 2.53142 4.07143 2.78571V9.21429C4.07143 9.46858 3.99602 9.71716 3.85475 9.92859C3.71347 10.14 3.51267 10.3048 3.27774 10.4021C3.0428 10.4994 2.78429 10.5249 2.53488 10.4753C2.28548 10.4257 2.05639 10.3032 1.87658 10.1234C1.69677 9.94361 1.57431 9.71452 1.52471 9.46512C1.4751 9.21571 1.50056 8.9572 1.59787 8.72226C1.69518 8.48733 1.85998 8.28653 2.07141 8.14525C2.28285 8.00398 2.53142 7.92857 2.78571 7.92857H9.21429C9.46858 7.92857 9.71716 8.00398 9.92859 8.14525C10.14 8.28653 10.3048 8.48733 10.4021 8.72226C10.4994 8.9572 10.5249 9.21571 10.4753 9.46512C10.4257 9.71452 10.3032 9.94361 10.1234 10.1234C9.94361 10.3032 9.71452 10.4257 9.46512 10.4753C9.21571 10.5249 8.9572 10.4994 8.72226 10.4021C8.48733 10.3048 8.28653 10.14 8.14525 9.92859C8.00398 9.71716 7.92857 9.46858 7.92857 9.21429V2.78571C7.92857 2.53142 8.00398 2.28285 8.14525 2.07141C8.28653 1.85998 8.48733 1.69518 8.72226 1.59787C8.9572 1.50056 9.21571 1.4751 9.46512 1.52471C9.71452 1.57431 9.94361 1.69677 10.1234 1.87658C10.3032 2.05639 10.4257 2.28548 10.4753 2.53488C10.5249 2.78429 10.4994 3.0428 10.4021 3.27774C10.3048 3.51267 10.14 3.71347 9.92859 3.85475C9.71716 3.99602 9.46858 4.07143 9.21429 4.07143H2.78571Z" stroke="#FFFFFF" stroke-linecap="round" stroke-linejoin="round"/></svg>)", 1.0f, &icon_w_px, &icon_h_px );

		const auto [header_tw, header_th] = xdraw::measure_text( "keybinds" );
		const auto header_w = inner_pad + icon_size + inner_pad + header_tw + text_pad_x * 2.0f + inner_pad;
		const auto header_inner_h = header_h - inner_pad * 2.0f;
		const auto inner_h = row_h - inner_pad * 2.0f;
		const auto master_u8 = static_cast< std::uint8_t >( 255.0f * master_alpha );

		draw_themed_hud_box( draw_list, x, base_ry, header_w, header_h, s, master_alpha );
		draw_list.rect_filled( x + inner_pad, base_ry + inner_pad + 1.0f, icon_size, header_inner_h - 1.0f,
							   s.accent.alpha( static_cast< std::uint8_t >( s.accent.a * master_alpha ) ),
							   xdraw::corner_radius{ s.tui_mode ? 0.0f : std::min( s.rounding, 3.0f ) } );

		if ( keybind_icon )
		{
			const auto icon_draw = icon_size - icon_inner_pad * 2.0f;
			const auto ix = std::floor( x + inner_pad + icon_inner_pad );
			const auto iy = std::floor( base_ry + inner_pad + ( header_inner_h - icon_draw ) * 0.5f + 1.0f );
			draw_list.image( ix, iy, icon_draw, icon_draw, keybind_icon.get( ), s.checkbox_mark_icon.alpha( static_cast< std::uint8_t >( s.checkbox_mark_icon.a * master_alpha ) ) );
		}

		const auto htx = x + inner_pad + icon_size + inner_pad;
		const auto htw = header_tw + text_pad_x * 2.0f;
		draw_list.rect_filled( htx, base_ry + inner_pad, htw, header_inner_h, s.child_bg.alpha( static_cast< std::uint8_t >( s.child_bg.a * master_alpha ) ), xdraw::corner_radius{ inner_r } );
		draw_list.text( htx + text_pad_x, base_ry + ( header_h - header_th ) * 0.5f + text_nudge, "keybinds", s.accent.alpha( static_cast< std::uint8_t >( s.accent.a * master_alpha ) ) );

		for ( auto& [name, state] : row_states )
			state.active_this_frame = false;

		float current_offset_y = header_h + row_spacing;
		for ( auto i = 0; i < count; ++i )
		{
			const auto& e = entries[ i ];
			auto& anim = row_states[ e.name ];

			if ( !anim.active_this_frame && anim.alpha.alpha( ) <= 0.01f )
				anim.offset_y.snap( current_offset_y );

			anim.active_this_frame = true;
			anim.alpha.fade_in( 0.2f );
			anim.offset_y.set_target( current_offset_y );
			anim.alpha.update( );
			anim.offset_y.update( );

			const auto row_alpha = anim.alpha.alpha( ) * master_alpha;
			const auto draw_y = base_ry + anim.offset_y.value( );
			const auto [nw, nh] = xdraw::measure_text( e.name );
			const auto row_u8 = static_cast< std::uint8_t >( 255.0f * row_alpha );

			if ( e.has_value_pill )
			{
				const auto [vw, vh] = xdraw::measure_text( e.value );
				const auto name_pill_w = nw + text_pad_x * 2.0f;
				const auto value_pill_w = vw + text_pad_x * 2.0f;
				const auto row_w = inner_pad + name_pill_w + inner_pad + value_pill_w + inner_pad;

				draw_themed_hud_box( draw_list, x, draw_y, row_w, row_h, s, row_alpha );
				draw_list.rect_filled( x + inner_pad, draw_y + inner_pad, name_pill_w, inner_h, s.child_bg.alpha( static_cast< std::uint8_t >( s.child_bg.a * row_alpha ) ), xdraw::corner_radius{ inner_r } );
				draw_list.text( x + inner_pad + text_pad_x, draw_y + ( row_h - nh ) * 0.5f + text_nudge, e.name, s.accent.alpha( static_cast< std::uint8_t >( s.accent.a * row_alpha ) ) );

				const auto vpx = x + inner_pad + name_pill_w + inner_pad;
				draw_list.rect_filled( vpx, draw_y + inner_pad, value_pill_w, inner_h, s.accent.alpha( static_cast< std::uint8_t >( s.accent.a * row_alpha ) ), xdraw::corner_radius{ inner_r } );
				draw_list.text( vpx + text_pad_x, draw_y + ( row_h - vh ) * 0.5f + text_nudge, e.value, s.checkbox_mark_icon.alpha( static_cast< std::uint8_t >( s.checkbox_mark_icon.a * row_alpha ) ) );
			}
			else
			{
				const auto name_pill_w = nw + text_pad_x * 2.0f;
				const auto row_w = inner_pad + name_pill_w + inner_pad;
				const auto text_col = ( e.mode == xui::bind_mode::toggle ) ? s.text_dim : s.accent;

				draw_themed_hud_box( draw_list, x, draw_y, row_w, row_h, s, row_alpha );
				draw_list.rect_filled( x + inner_pad, draw_y + inner_pad, name_pill_w, inner_h, s.child_bg.alpha( static_cast< std::uint8_t >( s.child_bg.a * row_alpha ) ), xdraw::corner_radius{ inner_r } );
				draw_list.text( x + inner_pad + text_pad_x, draw_y + ( row_h - nh ) * 0.5f + text_nudge, e.name, text_col.alpha( static_cast< std::uint8_t >( text_col.a * row_alpha ) ) );
			}

			current_offset_y += row_h + row_spacing;
		}

		for ( auto it = row_states.begin( ); it != row_states.end( ); )
		{
			if ( !it->second.active_this_frame )
			{
				it->second.alpha.fade_out( 0.15f );
				it->second.alpha.update( );
				it->second.offset_y.update( );

				if ( it->second.alpha.alpha( ) <= 0.001f )
				{
					it = row_states.erase( it );
					continue;
				}

				const auto row_alpha = it->second.alpha.alpha( ) * master_alpha;
				const auto draw_y = base_ry + it->second.offset_y.value( );
				const auto [nw, nh] = xdraw::measure_text( it->first.c_str( ) );
				const auto row_w = inner_pad + ( nw + text_pad_x * 2.0f ) + inner_pad;

				draw_themed_hud_box( draw_list, x, draw_y, row_w, row_h, s, row_alpha );
			}
			++it;
		}
	}


		void draw_watermark( xdraw::draw_list& list, const std::optional<local_player>& local )
		{
			const auto& cfg = settings::g_misc.m_watermark;
			if ( !cfg.enabled.value ) return;
			const auto [ width, height ] = xdraw::viewport_size( );
			if ( width <= 0 || height <= 0 ) return;
			const auto& style = xui::ctx( ).style;
			struct pill { std::string value, unit; };
			std::vector<pill> pills;
			const auto entities = runtime_entities( );
			const auto layout = current_player_bindings( );
			const auto controller = local && entities ? entities->by_handle( local->controller_handle ) : std::nullopt;
			if ( cfg.show_user.value && controller && layout ) {
				const auto name = memory::safe_read<std::uintptr_t>( controller->object + layout->name ).value_or( 0 );
				if ( name ) { auto value = memory::read_string( name, 64 ); if ( !value.empty( ) ) pills.push_back( { std::move( value ), {} } ); }
			}
			if ( cfg.show_map.value && local ) {
				auto map = current_map_name( );
				if ( !map.empty( ) ) pills.push_back( { std::move( map ), {} } );
			}
			if ( cfg.show_ping.value && controller && layout )
				if ( const auto ping = memory::safe_read<int>( controller->object + layout->ping ); ping && *ping >= 0 && *ping < 10000 ) pills.push_back( { std::to_string( *ping ), " ms" } );
			static float speed = 0.f, fps = 0.f;
			const auto dt = std::clamp( xdraw::delta_time( ), 0.f, 1.f );
			if ( cfg.show_velocity.value && local && local->alive( ) ) {
				speed += ( local->velocity.length_2d( ) - speed ) * std::min( 8.f * dt, 1.f );
				pills.push_back( { std::to_string( int( speed + .5f ) ), " u/s" } );
			} else speed = 0.f;
			if ( cfg.show_fps.value && dt > 0.f ) {
				const auto current = xdraw::framerate( );
				if ( fps <= 0.f ) fps = current;
				fps += ( current - fps ) * std::min( 2.f * dt, 1.f );
				pills.push_back( { std::to_string( int( fps + .5f ) ), " fps" } );
			}
			if ( cfg.show_tick.value ) pills.push_back( { std::to_string( int( 1.f / cstypes::tick_interval + .5f ) ), " tick" } );
			if ( cfg.show_time.value ) {
				const auto now = std::time( nullptr ); std::tm time{}; char buffer[ 16 ]{};
				if ( localtime_r( &now, &time ) && std::strftime( buffer, sizeof( buffer ), "%H:%M", &time ) ) pills.push_back( { buffer, {} } );
			}
			static int logo_w = 0, logo_h = 0;
			if ( !watermark_logo ) watermark_logo = xdraw::load_svg( R"(<svg width="15" height="12" viewBox="0 0 15 12" fill="none" xmlns="http://www.w3.org/2000/svg"><path d="M0.131688 9.02626L6.40009 0.551371C6.94385 -0.18379 8.07861 -0.18379 8.62237 0.551371L14.8681 8.99564C15.2003 9.44476 14.8666 10.0674 14.2937 10.0674H12.9205C12.5679 10.0674 12.2512 9.86022 12.1214 9.54481L10.2638 5.0302C10.1631 4.78558 9.91739 4.62489 9.64393 4.62489C9.52346 4.62489 9.43618 4.73535 9.46834 4.84701L11.2808 11.1405C11.4053 11.5727 11.0674 12 10.6014 12H9.36667C9.09606 12 8.86578 11.8102 8.82422 11.5529L7.71627 3.99646C7.68733 3.81739 7.36739 3.82052 7.33103 3.99836L5.84387 11.5738C5.79319 11.8214 5.56756 12 5.30526 12H4.07334C3.594 12 3.25442 11.5497 3.40311 11.1112L5.4932 4.94752C5.54344 4.79932 5.42867 4.64708 5.26665 4.64708H5.22153C4.95747 4.64708 4.71827 4.79707 4.61165 5.02955L2.5027 9.62798C2.36225 9.93422 2.04374 10.1288 1.69595 10.1208L0.689398 10.0978C0.124293 10.0848 -0.195983 9.46937 0.131756 9.02626H0.131688Z" fill="#111111"/></svg>)", 1.f, &logo_w, &logo_h );
			const char* brand_text = style.tui_mode ? "VELOCITY" : "velocity.cat";
			const auto [ name_w, name_h ] = xdraw::measure_text( brand_text );

			// Theme-aware inner margins so the badge and text never touch Skeet's 6px bezel+rainbow or chamfered corners
			const bool is_skeet = ( style.theme_mode == 5 );
			const float inset_top = is_skeet ? 8.f : 4.f;
			const float inset_bottom = is_skeet ? 6.f : 4.f;
			const float inset_x = is_skeet ? 7.f : ( style.chamfer > 0.0f ? 7.f : 5.f );
			const float h = is_skeet ? 32.f : ( style.chamfer > 0.0f ? 28.f : 26.f );

			const float badge_pad_x = 8.f;
			const float logo_gap = watermark_logo ? 6.f : 0.f;
			const float badge_inner_w = ( watermark_logo ? float( logo_w ) : 0.f ) + logo_gap + name_w;
			const float badge_w = std::ceil( badge_pad_x * 2.f + badge_inner_w );

			struct measured_pill {
				const pill* item{};
				float vw{}, vh{}, uw{}, uh{};
			};
			std::vector<measured_pill> mpills;
			mpills.reserve( pills.size( ) );
			constexpr float pill_gap = 16.f;
			constexpr float badge_to_pills = 10.f;
			float pills_w = 0.f;
			for ( std::size_t idx = 0; idx < pills.size( ); ++idx )
			{
				const auto& p = pills[ idx ];
				const auto [ vw, vh ] = xdraw::measure_text( p.value.c_str( ) );
				const auto [ uw, uh ] = p.unit.empty( ) ? std::pair{ 0.f, 0.f } : xdraw::measure_text( p.unit.c_str( ) );
				mpills.push_back( { &p, vw, vh, uw, uh } );
				pills_w += vw + uw;
				if ( idx > 0 ) pills_w += pill_gap;
			}

			const float right_pad = pills.empty( ) ? inset_x : ( inset_x + 4.f );
			const float total = std::ceil( inset_x + badge_w + ( pills.empty( ) ? 0.f : ( badge_to_pills + pills_w ) ) + right_pad );
			const float x = std::floor( float( width ) - total - 14.f );
			const float y = 12.f;
			const float content_y = y + inset_top;
			const float content_h = h - inset_top - inset_bottom;

			draw_themed_hud_box( list, x, y, total, h, style, 1.0f );

			// Brand badge (symmetric left/right padding, vertically centered in inner content area)
			float cx = std::floor( x + inset_x );
			const float badge_r = ( style.tui_mode || is_skeet ) ? 0.0f : ( style.chamfer > 0.0f ? 2.0f : 5.0f );
			list.rect_filled( cx, content_y, badge_w, content_h, style.accent, xdraw::corner_radius{ badge_r } );
			if ( watermark_logo )
			{
				list.image( std::floor( cx + badge_pad_x ),
							std::floor( content_y + ( content_h - float( logo_h ) ) * 0.5f ),
							float( logo_w ), float( logo_h ), watermark_logo.get( ), style.checkbox_mark_icon );
			}
			list.text( std::floor( cx + badge_pad_x + ( watermark_logo ? float( logo_w ) + logo_gap : 0.f ) ),
					   std::floor( content_y + ( content_h - name_h ) * 0.5f ),
					   brand_text, style.checkbox_mark_icon );
			cx += badge_w + badge_to_pills;

			for ( std::size_t idx = 0; idx < mpills.size( ); ++idx )
			{
				const auto& mp = mpills[ idx ];
				if ( idx > 0 )
				{
					const float sep_x = std::floor( cx - pill_gap * 0.5f );
					const float sep_top = content_y + 2.f;
					const float sep_bot = content_y + content_h - 2.f;
					if ( style.tui_mode || is_skeet )
						list.line( sep_x, sep_top, sep_x, sep_bot, style.accent.alpha( 135 ), 1.0f );
					else if ( style.theme_mode == 3 )
						list.circle_filled( sep_x, content_y + content_h * 0.5f, 1.5f, style.accent.alpha( 130 ) );
					else
						list.line( sep_x - 2.f, sep_bot, sep_x + 2.f, sep_top, style.accent.alpha( 95 ), 1.1f );
				}
				const float tx = std::floor( cx );
				const float ty = std::floor( content_y + ( content_h - mp.vh ) * 0.5f );
				list.text( tx, ty, mp.item->value.c_str( ), style.text );
				if ( !mp.item->unit.empty( ) )
				{
					list.text( std::floor( tx + mp.vw ), std::floor( content_y + ( content_h - mp.uh ) * 0.5f ),
							   mp.item->unit.c_str( ), style.accent );
				}
				cx += mp.vw + mp.uw + pill_gap;
			}
		}

		void draw_spotify_player( xdraw::draw_list& list )
		{
			const auto& cfg = settings::g_misc.m_spotify;
			if ( !cfg.enabled.value )
			{
				spotify_mpris::g_want_poll.store( false, std::memory_order_release );
				return;
			}
			spotify_mpris::ensure_started( );
			const auto snap = spotify_mpris::snapshot( );
			if ( !snap.active || snap.title.empty( ) ) return;

			const auto [ width, height ] = xdraw::viewport_size( );
			if ( width <= 0 || height <= 0 ) return;
			const auto& style = xui::ctx( ).style;
			const auto& input = xui::ctx( ).input;

			constexpr float card_w = 278.0f;
			constexpr float card_h = 58.0f;
			const float x = float( width ) - card_w - 14.0f;
			const float y = settings::g_misc.m_watermark.enabled.value ? 46.0f : 12.0f;

			draw_themed_hud_box( list, x, y, card_w, card_h, style, 1.0f );

			// Left animated 5-bar equalizer badge
			const float eq_x = x + 8.0f;
			const float eq_y = y + 9.0f;
			const float eq_size = 32.0f;
			const float eq_r = ( style.tui_mode || style.theme_mode == 5 ) ? 0.0f : ( style.chamfer > 0.0f ? 2.0f : 6.0f );
			list.rect_filled( eq_x, eq_y, eq_size, eq_size, style.child_bg, xdraw::corner_radius{ eq_r } );
			list.rect( eq_x, eq_y, eq_size, eq_size, style.accent.alpha( 95 ), xdraw::corner_radius{ eq_r }, 1.0f );

			static float eq_time = 0.0f;
			eq_time += std::clamp( xdraw::delta_time( ), 0.0f, 0.05f );
			for ( int b = 0; b < 5; ++b )
			{
				const float phase = eq_time * ( 5.2f + b * 1.3f ) + b * 1.15f;
				const float h_frac = snap.playing ? ( 0.25f + 0.75f * ( 0.5f + 0.5f * std::sin( phase ) ) ) : 0.16f;
				const float bh = std::max( 3.0f, ( eq_size - 10.0f ) * h_frac );
				const float bx = eq_x + 5.0f + b * 4.7f;
				const float by = eq_y + eq_size - 5.0f - bh;
				list.rect_filled( bx, by, 3.0f, bh, style.accent, xdraw::corner_radius{ style.tui_mode ? 0.0f : 1.0f } );
			}

			// Right-side compact controls (Prev / Play-Pause / Next)
			const float ctrl_w = cfg.show_controls.value ? 62.0f : 0.0f;
			const float text_x = eq_x + eq_size + 10.0f;
			const float text_max_w = std::max( 60.0f, card_w - ( text_x - x ) - ctrl_w - 10.0f );

			const auto title_str = xui::truncate( snap.title, text_max_w );
			const auto artist_str = xui::truncate( snap.artist.empty( ) ? snap.player_name : snap.artist, text_max_w );
			list.text( text_x, y + 9.0f, title_str, style.text );
			list.text( text_x, y + 25.0f, artist_str, style.text_dim );

			if ( cfg.show_controls.value )
			{
				const float cx0 = x + card_w - ctrl_w - 6.0f;
				const float cy0 = y + 14.0f;
				constexpr float bw = 18.0f, bh = 18.0f, bgap = 3.0f;
				const char* icons[ 3 ]{ "<", snap.playing ? "||" : ">", ">" };
				for ( int i = 0; i < 3; ++i )
				{
					const float bx = cx0 + i * ( bw + bgap );
					const xui::rect br{ bx, cy0, bw, bh };
					const bool hov = input.in_rect( br );
					const auto bcol = hov ? style.accent.alpha( 75 ) : style.child_bg;
					list.rect_filled( bx, cy0, bw, bh, bcol, xdraw::corner_radius{ style.tui_mode ? 0.0f : 3.0f } );
					list.rect( bx, cy0, bw, bh, hov ? style.accent : style.child_border,
							   xdraw::corner_radius{ style.tui_mode ? 0.0f : 3.0f }, 1.0f );
					const auto [ iw, ih ] = xdraw::measure_text( icons[ i ] );
					list.text( std::floor( bx + ( bw - iw ) * 0.5f ), std::floor( cy0 + ( bh - ih ) * 0.5f ),
							   icons[ i ], hov ? style.text : style.accent );
					if ( hov && input.mouse_clicked )
					{
						spotify_mpris::g_pending_cmd.store( i + 1, std::memory_order_release );
					}
				}
			}

			// Smoothly interpolated track progress bar at bottom
			std::int64_t pos_us = snap.position_us;
			if ( snap.playing && snap.sampled_at != std::chrono::steady_clock::time_point{} )
			{
				const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
					std::chrono::steady_clock::now( ) - snap.sampled_at ).count( );
				pos_us += std::max<std::int64_t>( 0, elapsed );
			}
			const float progress = ( snap.length_us > 0 )
				? std::clamp( static_cast<float>( pos_us ) / static_cast<float>( snap.length_us ), 0.0f, 1.0f )
				: 0.0f;

			const float bar_x = x + 8.0f;
			const float bar_y = y + card_h - 10.0f;
			const float bar_w = card_w - 16.0f;
			const float bar_h = style.tui_mode ? 5.0f : 3.0f;

			if ( style.tui_mode )
			{
				list.rect_filled( bar_x, bar_y, bar_w, bar_h, style.child_bg, xdraw::corner_radius{ 0.0f } );
				const float fw = bar_w * progress;
				for ( float sx = 0.0f; sx < fw; sx += 5.0f )
				{
					list.rect_filled( bar_x + sx, bar_y, std::min( 3.5f, fw - sx ), bar_h, style.accent, xdraw::corner_radius{ 0.0f } );
				}
			}
			else
			{
				const float br = ( style.theme_mode == 3 ) ? 1.5f : 0.0f;
				list.rect_filled( bar_x, bar_y, bar_w, bar_h, style.slider_track, xdraw::corner_radius{ br } );
				const float fw = bar_w * progress;
				if ( fw > 0.5f )
				{
					list.rect_filled( bar_x, bar_y, fw, bar_h, style.accent, xdraw::corner_radius{ br } );
					if ( style.theme_mode == 4 || style.theme_mode == 3 )
					{
						xdraw::get_glow( ).line( bar_x, bar_y + bar_h * 0.5f, bar_x + fw, bar_y + bar_h * 0.5f,
												 style.accent.alpha( 130 ), 3.0f );
					}
				}
			}
		}
		void draw_hat( xdraw::draw_list& draw_list, const std::optional<local_player>& local )
		{
			const auto& cfg = settings::g_misc.m_hud.m_hat;
			if ( !cfg.enabled.value || !settings::g_misc.m_camera.thirdperson.value || !local || !local->alive( ) || !visual_camera.valid ) return;
		const auto& primary_col = cfg.color.value;
		const auto& secondary_col = cfg.secondary_color.value;

		const auto entities = runtime_entities( );
		const auto layout = current_player_bindings( );
		const auto pawn = entities ? entities->by_handle( local->pawn_handle ) : std::nullopt;
		if ( !pawn || !layout ) return;
		const auto game_scene_node = memory::safe_read<std::uintptr_t>( pawn->object + layout->scene ).value_or( 0 );
		if ( !game_scene_node || layout->bones.stride != sizeof( bone_data ) || layout->bones.position != offsetof( bone_data, position ) ) return;
		const auto hitbox_set = query_hitboxes( game_scene_node );
		if ( hitbox_set.count < 1 || hitbox_set.entries[ 0 ].bone < 0 ) return;
		const auto& head_hb = hitbox_set.entries[ 0 ];
		const auto cache = memory::safe_read<std::uintptr_t>( game_scene_node + layout->bones.cache ).value_or( 0 );
		const auto count = memory::safe_read<std::uint16_t>( game_scene_node + layout->bones.count ).value_or( 0 );
		const auto index = unsigned( cstypes::bone_ids::head );
		if ( !cache || index >= count ) return;
		const auto head = memory::safe_read<bone_data>( cache + index * layout->bones.stride );
		if ( !head || !std::isfinite( head->position.x ) || !std::isfinite( head->position.y ) || !std::isfinite( head->position.z ) || head->position.length_sqr( ) < 1.f ) return;
		const auto& head_bone = *head;

		const auto hb_mid = ( head_hb.mins + head_hb.maxs ) * 0.5f;
		const auto center = head_bone.rotation.rotate_vector( hb_mid ) + head_bone.position;

		const auto capsule_a = head_bone.rotation.rotate_vector( head_hb.mins - hb_mid ) + center;
		const auto capsule_b = head_bone.rotation.rotate_vector( head_hb.maxs - hb_mid ) + center;
		const auto top_cap = ( capsule_a.z > capsule_b.z ) ? capsule_a : capsule_b;
		const auto up_world = ( top_cap - center ).normalized( );

		auto right_world = up_world.cross( math::vector3{ 0.0f, 1.0f, 0.0f } );
		if ( right_world.length_sqr( ) < 0.001f )
		{
			right_world = math::vector3{ 1.0f, 0.0f, 0.0f };
		}
		else
		{
			right_world = right_world.normalized( );
		}

		const auto forward_world = up_world.cross( right_world ).normalized( );
		const auto hat_origin = top_cap + up_world * 0.55f;

		constexpr auto segments{ 32 };

		auto project_ring = [ & ]( const math::vector3& ring_center, float radius, math::vector2* out, int count ) -> bool
			{
				for ( auto i = 0; i < count; ++i )
				{
					const auto angle = ( static_cast< float >( i ) / static_cast< float >( count ) ) * 2.0f * std::numbers::pi_v< float >;
					const auto world_pt = ring_center + right_world * ( std::cos( angle ) * radius ) + forward_world * ( std::sin( angle ) * radius );

					const auto sp = visual_camera.project( world_pt );
					if ( !camera_frame::projection_valid( sp ) )
					{
						return false;
					}

					out[ i ] = { sp.x, sp.y };
				}

				return true;
			};

		auto draw_ring = [ & ]( const math::vector2* pts, int count, const xdraw::color& col, float thickness )
			{
				for ( auto i = 0; i < count; ++i )
				{
					const auto next = ( i + 1 ) % count;
					draw_list.line( pts[ i ].x, pts[ i ].y, pts[ next ].x, pts[ next ].y, col, thickness );
				}
			};

		if ( cfg.type == settings::misc::hud::hat::hat_type::kasa )
		{
			constexpr auto base_radius{ 12.2f };
			constexpr auto cone_height{ 7.8f };
			constexpr int rim_points{ 48 };

			const auto peak_world = hat_origin + up_world * cone_height;
			const auto peak_sp = visual_camera.project( peak_world );
			if ( !camera_frame::projection_valid( peak_sp ) )
			{
				return;
			}

			const math::vector2 peak{ peak_sp.x, peak_sp.y };
			std::array<math::vector2, rim_points> base{ };
			std::array<math::vector2, rim_points> mid_ring{ };
			const auto mid_origin = hat_origin + up_world * ( cone_height * 0.45f );

			for ( int i = 0; i < rim_points; ++i )
			{
				const float angle = ( static_cast<float>( i ) / static_cast<float>( rim_points ) ) * 2.0f * std::numbers::pi_v<float>;
				const float ca = std::cos( angle ), sa = std::sin( angle );
				const auto world_pt = hat_origin + right_world * ( ca * base_radius ) + forward_world * ( sa * base_radius );
				const auto mid_pt = mid_origin + right_world * ( ca * ( base_radius * 0.55f ) ) + forward_world * ( sa * ( base_radius * 0.55f ) );

				const auto sp = visual_camera.project( world_pt );
				const auto mp = visual_camera.project( mid_pt );
				if ( !camera_frame::projection_valid( sp ) || !camera_frame::projection_valid( mp ) )
				{
					return;
				}
				base[ i ] = { sp.x, sp.y };
				mid_ring[ i ] = { mp.x, mp.y };
			}

			// Smooth rotating color wave between primary and secondary color
			const float wave_t = static_cast<float>(
				std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( ) ) * 1.4f;
			const auto blend_col = [ & ]( float frac, std::uint8_t alpha ) -> xdraw::color {
				const float s = 0.5f + 0.5f * std::sin( frac * 2.0f * std::numbers::pi_v<float> + wave_t );
				const auto lerp8 = [ s ]( std::uint8_t a, std::uint8_t b ) {
					return static_cast<std::uint8_t>( std::clamp( a + ( b - a ) * s, 0.0f, 255.0f ) );
				};
				return xdraw::color{ lerp8( primary_col.r, secondary_col.r ),
									 lerp8( primary_col.g, secondary_col.g ),
									 lerp8( primary_col.b, secondary_col.b ), alpha };
			};

			// 1. Translucent 3D filled cone facets
			const auto fill_a = static_cast<std::uint8_t>( std::clamp( primary_col.a * 0.24f, 18.0f, 88.0f ) );
			for ( int i = 0; i < rim_points; ++i )
			{
				const int next = ( i + 1 ) % rim_points;
				const float tri[ 6 ]{ peak.x, peak.y, base[ i ].x, base[ i ].y, base[ next ].x, base[ next ].y };
				const float frac = static_cast<float>( i ) / static_cast<float>( rim_points );
				draw_list.convex_filled( { tri, 6 }, blend_col( frac, fill_a ) );
			}

			// 2. Subtle mid contour ring & neon glowing outer rim
			const bool do_glow = cfg.glow.value;
			const float g_str = std::clamp( cfg.glow_strength.value, 0.0f, 1.0f );
			auto& glow = xdraw::get_glow( );

			for ( int i = 0; i < rim_points; ++i )
			{
				const int next = ( i + 1 ) % rim_points;
				const float frac = static_cast<float>( i ) / static_cast<float>( rim_points );
				const auto rim_c = blend_col( frac, primary_col.a );
				const auto mid_c = blend_col( frac + 0.25f, static_cast<std::uint8_t>( primary_col.a * 0.32f ) );

				draw_list.line( mid_ring[ i ].x, mid_ring[ i ].y, mid_ring[ next ].x, mid_ring[ next ].y, mid_c, 0.9f );
				if ( do_glow )
				{
					const auto ga = static_cast<std::uint8_t>( rim_c.a * g_str * 0.75f );
					glow.line( base[ i ].x, base[ i ].y, base[ next ].x, base[ next ].y, rim_c.alpha( ga ), 4.2f );
				}
				draw_list.line( base[ i ].x, base[ i ].y, base[ next ].x, base[ next ].y, rim_c, 1.8f );
			}

			// 3. Soft radial ribs every 6th segment + glowing apex glint
			for ( int i = 0; i < rim_points; i += 6 )
			{
				const float frac = static_cast<float>( i ) / static_cast<float>( rim_points );
				const auto rib_c = blend_col( frac, static_cast<std::uint8_t>( secondary_col.a * 0.42f ) );
				draw_list.line( base[ i ].x, base[ i ].y, peak.x, peak.y, rib_c, 0.85f );
			}
			if ( do_glow )
			{
				glow.circle_filled( peak.x, peak.y, 4.5f, primary_col.alpha( static_cast<std::uint8_t>( primary_col.a * g_str * 0.7f ) ) );
			}
			draw_list.circle_filled( peak.x, peak.y, 1.6f, xdraw::color{ 255, 255, 255, primary_col.a } );
			return;
		}

		constexpr auto brim_radius{ 6.5f };
		constexpr auto crown_base_radius{ 5.0f };
		constexpr auto crown_top_radius{ 4.2f };
		constexpr auto crown_height{ 3.0f };
		constexpr auto brim_droop{ 1.5f };
		constexpr auto dome_height{ 1.8f };

		constexpr auto crown_stitches{ 2 };
		constexpr auto brim_stitches{ 4 };
		constexpr auto stitch_dash_on{ 3.0f };
		constexpr auto stitch_dash_off{ 3.0f };

		const auto junction_center = hat_origin;
		const auto crown_top_center = junction_center + up_world * crown_height;
		const auto brim_edge_center = junction_center - up_world * brim_droop;

		auto draw_ring_dashed = [ & ]( const math::vector2* pts, int count, const xdraw::color& col, float thickness, float dash_on, float dash_off )
			{
				auto accum{ 0.0f };
				auto drawing{ true };

				for ( auto i = 0; i < count; ++i )
				{
					const auto next = ( i + 1 ) % count;
					const auto dx = pts[ next ].x - pts[ i ].x;
					const auto dy = pts[ next ].y - pts[ i ].y;
					const auto seg_len = std::sqrt( dx * dx + dy * dy );

					if ( seg_len < 0.001f )
					{
						continue;
					}

					auto t_start{ 0.0f };

					while ( t_start < 1.0f )
					{
						const auto budget = drawing ? dash_on : dash_off;
						const auto remaining = budget - accum;
						const auto t_step = remaining / seg_len;
						const auto t_end = std::min( t_start + t_step, 1.0f );

						if ( drawing )
						{
							const auto x0 = pts[ i ].x + dx * t_start;
							const auto y0 = pts[ i ].y + dy * t_start;
							const auto x1 = pts[ i ].x + dx * t_end;
							const auto y1 = pts[ i ].y + dy * t_end;
							draw_list.line( x0, y0, x1, y1, col, thickness );
						}

						accum += ( t_end - t_start ) * seg_len;

						if ( accum >= budget - 0.01f )
						{
							drawing = !drawing;
							accum = 0.0f;
						}

						t_start = t_end;
					}
				}
			};

		auto find_extremes = [ & ]( const math::vector2* pts, int count, int& out_left, int& out_right )
			{
				auto min_x = std::numeric_limits< float >::max( );
				auto max_x = std::numeric_limits< float >::lowest( );
				out_left = 0;
				out_right = 0;

				for ( auto i = 0; i < count; ++i )
				{
					if ( pts[ i ].x < min_x ) { min_x = pts[ i ].x; out_left = i; }
					if ( pts[ i ].x > max_x ) { max_x = pts[ i ].x; out_right = i; }
				}
			};

		math::vector2 brim_pts[ segments ];
		math::vector2 junction_pts[ segments ];
		math::vector2 crown_top_pts[ segments ];

		if ( !project_ring( brim_edge_center, brim_radius, brim_pts, segments ) )
		{
			return;
		}

		if ( !project_ring( junction_center, crown_base_radius, junction_pts, segments ) )
		{
			return;
		}

		if ( !project_ring( crown_top_center, crown_top_radius, crown_top_pts, segments ) )
		{
			return;
		}

		const auto pole_world = crown_top_center + up_world * dome_height;
		const auto pole_sp = visual_camera.project( pole_world );

		if ( !camera_frame::projection_valid( pole_sp ) )
		{
			return;
		}

		int brim_l{}, brim_r{}, junc_l{}, junc_r{}, top_l{}, top_r{};
		find_extremes( brim_pts, segments, brim_l, brim_r );
		find_extremes( junction_pts, segments, junc_l, junc_r );
		find_extremes( crown_top_pts, segments, top_l, top_r );

		constexpr auto arc_steps{ 16 };
		math::vector2 arc_left[ arc_steps + 1 ];
		math::vector2 arc_right[ arc_steps + 1 ];

		const auto left_azimuth = ( static_cast< float >( top_l ) / static_cast< float >( segments ) ) * 2.0f * std::numbers::pi_v< float >;
		const auto right_azimuth = ( static_cast< float >( top_r ) / static_cast< float >( segments ) ) * 2.0f * std::numbers::pi_v< float >;

		for ( auto i = 0; i <= arc_steps; ++i )
		{
			const auto t = static_cast< float >( i ) / static_cast< float >( arc_steps );
			const auto phi = t * ( std::numbers::pi_v< float > *0.5f );
			const auto r = crown_top_radius * std::cos( phi );
			const auto h = std::sin( phi ) * dome_height;

			const auto left_world = crown_top_center + up_world * h + right_world * ( std::cos( left_azimuth ) * r ) + forward_world * ( std::sin( left_azimuth ) * r );
			const auto right_world_pt = crown_top_center + up_world * h + right_world * ( std::cos( right_azimuth ) * r ) + forward_world * ( std::sin( right_azimuth ) * r );

			const auto lsp = visual_camera.project( left_world );
			const auto rsp = visual_camera.project( right_world_pt );

			arc_left[ i ] = { lsp.x, lsp.y };
			arc_right[ i ] = { rsp.x, rsp.y };
		}

		if ( cfg.glow.value )
		{
			auto& glow = xdraw::get_glow( );
			const auto ga = static_cast< std::uint8_t >( static_cast< float >( primary_col.a ) * std::clamp( cfg.glow_strength.value, 0.f, 1.f ) );
			const auto glow_col = xdraw::color{ primary_col.r, primary_col.g, primary_col.b, ga };

			for ( auto i = 0; i < segments; ++i )
			{
				const auto next = ( i + 1 ) % segments;
				glow.line( brim_pts[ i ].x, brim_pts[ i ].y, brim_pts[ next ].x, brim_pts[ next ].y, glow_col, 3.0f );
			}

			for ( auto i = 0; i < arc_steps; ++i )
			{
				glow.line( arc_left[ i ].x, arc_left[ i ].y, arc_left[ i + 1 ].x, arc_left[ i + 1 ].y, glow_col, 3.0f );
				glow.line( arc_right[ i ].x, arc_right[ i ].y, arc_right[ i + 1 ].x, arc_right[ i + 1 ].y, glow_col, 3.0f );
			}
		}

		draw_ring( brim_pts, segments, primary_col, 1.4f );
		draw_ring( junction_pts, segments, primary_col, 1.2f );

		draw_list.line( brim_pts[ brim_l ].x, brim_pts[ brim_l ].y, junction_pts[ junc_l ].x, junction_pts[ junc_l ].y, primary_col, 1.4f );
		draw_list.line( brim_pts[ brim_r ].x, brim_pts[ brim_r ].y, junction_pts[ junc_r ].x, junction_pts[ junc_r ].y, primary_col, 1.4f );

		draw_list.line( junction_pts[ junc_l ].x, junction_pts[ junc_l ].y, crown_top_pts[ top_l ].x, crown_top_pts[ top_l ].y, primary_col, 1.2f );
		draw_list.line( junction_pts[ junc_r ].x, junction_pts[ junc_r ].y, crown_top_pts[ top_r ].x, crown_top_pts[ top_r ].y, primary_col, 1.2f );

		for ( auto i = 0; i < arc_steps; ++i )
		{
			draw_list.line( arc_left[ i ].x, arc_left[ i ].y, arc_left[ i + 1 ].x, arc_left[ i + 1 ].y, primary_col, 1.2f );
			draw_list.line( arc_right[ i ].x, arc_right[ i ].y, arc_right[ i + 1 ].x, arc_right[ i + 1 ].y, primary_col, 1.2f );
		}

		const auto stitch_a = static_cast< std::uint8_t >( static_cast< float >( secondary_col.a ) * 0.7f );
		const auto stitch_draw_col = xdraw::color{ secondary_col.r, secondary_col.g, secondary_col.b, stitch_a };

		for ( auto s = 1; s <= crown_stitches; ++s )
		{
			const auto t = static_cast< float >( s ) / static_cast< float >( crown_stitches + 1 );
			const auto lerp_center = junction_center + ( crown_top_center - junction_center ) * t;
			const auto lerp_radius = crown_base_radius + ( crown_top_radius - crown_base_radius ) * t;

			math::vector2 stitch_ring[ segments ];
			if ( !project_ring( lerp_center, lerp_radius, stitch_ring, segments ) )
			{
				continue;
			}

			draw_ring_dashed( stitch_ring, segments, stitch_draw_col, 0.6f, stitch_dash_on, stitch_dash_off );
		}

		for ( auto s = 1; s <= brim_stitches; ++s )
		{
			const auto t = static_cast< float >( s ) / static_cast< float >( brim_stitches + 1 );
			const auto lerp_center = junction_center + ( brim_edge_center - junction_center ) * t;
			const auto lerp_radius = crown_base_radius + ( brim_radius - crown_base_radius ) * t;

			math::vector2 stitch_ring[ segments ];
			if ( !project_ring( lerp_center, lerp_radius, stitch_ring, segments ) )
			{
				continue;
			}

			draw_ring_dashed( stitch_ring, segments, stitch_draw_col, 0.6f, stitch_dash_on, stitch_dash_off );
		}
	}

	}
	bool hud_active( )
	{
		if ( settings::g_misc.m_impacts.miss_log.value ) return true;
		if ( have_active_binds( ) || std::chrono::steady_clock::now( ) - last_keybind_time < std::chrono::milliseconds( 400 ) ) return true;
		if ( settings::g_misc.m_watermark.enabled.value || settings::g_misc.m_spotify.enabled.value ) return true;
		const auto local = latest_local_player( );
		if ( !local || !local->alive( ) || local->in_cinematic || local->in_freezetime )
		{
			return false;
		}
		const auto& cfg = settings::g_misc.m_hud;
		return ( cfg.m_scope.enabled.value && local->scoped ) || game_hud.scope_animation( ) > .01f ||
			   cfg.m_crosshair.enabled.value || cfg.m_velocity.counter.value || cfg.m_velocity.chart.value ||
			   cfg.m_hat.enabled.value || legit_fov_group( *local );
	}
	void draw_game_hud( )
	{
		auto& list = xdraw::get( xdraw::layer::bottom );
		auto local = latest_local_player( );
		const bool tui_font = xui::ctx( ).style.tui_mode && rendering::g_fonts.mono[ rendering::fonts::size::normal ];
		if ( tui_font )
		{
			xdraw::push_font( rendering::g_fonts.mono[ rendering::fonts::size::normal ] );
		}
		draw_keybinds( list );
		draw_watermark( list, local );
		draw_spotify_player( list );
		draw_hat( list, local );
		if ( local ) draw_legit_fov( list, *local );
		std::optional<scope_frame> scope;
		if ( local && local->alive( ) && !local->in_cinematic && !local->in_freezetime &&
			 settings::g_misc.m_hud.m_scope.enabled.value && ( local->scoped || game_hud.scope_animation( ) > .01f ) &&
			 game_hud.wants_scope_sample( ) )
		{
			const auto entities = runtime_entities( );
			const auto fov = current_camera_fov( );
			if ( fov && entities )
			{
				scope = read_scope_runtime( *entities, *local, *fov, latest_convars( ).jump_impulse );
			}
		}
		game_hud.draw( list, local, scope );
		if ( tui_font )
		{
			xdraw::pop_font( );
		}
	}
	void reset_game_hud( )
	{
		game_hud.reset( );
		watermark_logo.reset( );
		keybind_icon.reset( );
	}
	void hud::reset( )
	{
		m_velocity_history = { };
		m_velocity_history_head = m_velocity_history_count = 0;
		m_velocity_smoothed = 0;
		m_velocity_scale = 50;
		identity_ = 0;
		active_ = scoped_ = false;
		m_scope_anim = m_cached_spread_pixels = m_spread_smooth = 0;
		m_scope_update_frame = 0;
		scope_weapon_ = 0;
	}


	void hud::draw( xdraw::draw_list& list, const std::optional<local_player>& local,
					const std::optional<scope_frame>& scope )
	{
		if ( !local || !local->alive( ) )
		{
			reset( );
			return;
		}
		if ( local->in_cinematic || local->in_freezetime )
		{
			return;
		}
		if ( !active_ || identity_ != local->identity( ) )
		{
			reset( );
			identity_ = local->identity( );
			active_ = true;
			m_velocity_smoothed = local->velocity.length_2d( );
		}
		scoped_ = local->scoped;
		const auto [ width, height ] = xdraw::viewport_size( );
		if ( width <= 0 || height <= 0 )
		{
			return;
		}
		do_scope( list, width * .5f, height * .5f, float( height ), scope );
		do_crosshair( list, width * .5f, height * .5f );
		do_velocity( list, width * .5f, static_cast<float>( height ), local->velocity );
	}
	void hud::do_crosshair( xdraw::draw_list& draw_list, float cx, float cy ) const
	{
		const auto& cfg = settings::g_misc.m_hud.m_crosshair;
		if ( !cfg.enabled.value )
		{
			return;
		}

		if ( this->m_scope_anim > 0.01f )
		{
			return;
		}

		const auto s = cfg.size;
		const auto o = cfg.outline;

		if ( o > 0.0f )
		{
			draw_list.rect_filled( cx - s - o, cy - s - o, ( s + o ) * 2.0f, ( s + o ) * 2.0f, cfg.outline_color );
		}

		draw_list.rect_filled( cx - s, cy - s, s * 2.0f, s * 2.0f, cfg.color );
	}

	void hud::do_scope( xdraw::draw_list& draw_list, float cx, float cy, float screen_h,
						const std::optional<scope_frame>& scope )
	{
		const auto& cfg = settings::g_misc.m_hud.m_scope;
		if ( !cfg.enabled.value )
		{
			m_scope_anim = m_cached_spread_pixels = m_spread_smooth = 0.0f;
			m_scope_update_frame = 0;
			return;
		}

		const auto is_scoped = this->scoped_;

		this->m_scope_anim = std::lerp( this->m_scope_anim, is_scoped ? 1.0f : 0.0f,
										std::min( xdraw::delta_time( ) * cfg.anim_speed, 1.0f ) );
		if ( this->m_scope_anim < 0.01f )
		{
			this->m_cached_spread_pixels = 0.0f;
			this->m_scope_update_frame = 0;
			return;
		}

		++this->m_scope_update_frame;
		const auto should_recalc = this->m_scope_update_frame >= 2 || this->m_cached_spread_pixels <= 0.0f;

		if ( should_recalc )
		{
			this->m_scope_update_frame = 0;

			if ( scope )
			{
				if ( scope_weapon_ != scope->weapon )
				{
					m_cached_spread_pixels = m_spread_smooth = 0;
					scope_weapon_ = scope->weapon;
				}
				if ( auto pixels = scope_spread_pixels( *scope, screen_h ) )
				{
					m_cached_spread_pixels = *pixels;
				}
			}
		}

		this->m_spread_smooth = std::lerp( this->m_spread_smooth, this->m_cached_spread_pixels,
										   std::min( xdraw::delta_time( ) * 50.0f, 1.0f ) );

		const auto [ vp_w, vp_h ] = xdraw::viewport_size( );
		const int style = std::clamp( cfg.style.value, 0, 4 );
		const bool use_spread = cfg.spread_gap.value && ( style != 0 );
		const float base_gap = use_spread ? std::max( cfg.gap.value, this->m_spread_smooth ) : cfg.gap.value;
		const float gap = ( style == 0 ) ? cfg.gap.value : ( base_gap + ( 40.0f * ( 1.0f - this->m_scope_anim ) ) );
		const float length = cfg.line_length * this->m_scope_anim;
		const float thick = std::max( 0.5f, cfg.thickness.value );

		// Style 0: Crosshair Lines — 1:1 vanilla CS2 black scope lines, instant, NO black borders, NO spread blur
		if ( style == 0 )
		{
			if ( !is_scoped ) return;
			const auto col = cfg.classic_black.value
								 ? xdraw::color{ 0, 0, 0, 255 }
								 : cfg.color.value;
			const float px = std::floor( cx );
			const float py = std::floor( cy );
			const float t = std::max( 1.0f, std::round( thick ) );
			const float half_t = std::floor( t * 0.5f );

			if ( cfg.outline.value && !cfg.classic_black.value )
			{
				const auto oc = xdraw::color{ 0, 0, 0, 210 };
				if ( gap <= 0.5f )
				{
					draw_list.rect_filled( 0.0f, py - half_t - 1.0f, vp_w, t + 2.0f, oc );
					draw_list.rect_filled( px - half_t - 1.0f, 0.0f, t + 2.0f, vp_h, oc );
				}
				else
				{
					draw_list.rect_filled( 0.0f, py - half_t - 1.0f, std::max( 0.0f, px - gap ), t + 2.0f, oc );
					draw_list.rect_filled( px + gap, py - half_t - 1.0f, std::max( 0.0f, vp_w - ( px + gap ) ), t + 2.0f, oc );
					draw_list.rect_filled( px - half_t - 1.0f, 0.0f, t + 2.0f, std::max( 0.0f, py - gap ), oc );
					draw_list.rect_filled( px - half_t - 1.0f, py + gap, t + 2.0f, std::max( 0.0f, vp_h - ( py + gap ) ), oc );
				}
			}

			if ( gap <= 0.5f )
			{
				draw_list.rect_filled( 0.0f, py - half_t, vp_w, t, col );
				draw_list.rect_filled( px - half_t, 0.0f, t, vp_h, col );
			}
			else
			{
				draw_list.rect_filled( 0.0f, py - half_t, std::max( 0.0f, px - gap ), t, col );
				draw_list.rect_filled( px + gap, py - half_t, std::max( 0.0f, vp_w - ( px + gap ) ), t, col );
				draw_list.rect_filled( px - half_t, 0.0f, t, std::max( 0.0f, py - gap ), col );
				draw_list.rect_filled( px - half_t, py + gap, t, std::max( 0.0f, vp_h - ( py + gap ) ), col );
			}

			if ( cfg.center_dot.value )
			{
				draw_list.rect_filled( px - half_t - 1.0f, py - half_t - 1.0f, t + 2.0f, t + 2.0f, col );
			}
			return;
		}

		const auto alpha = static_cast<std::uint8_t>( cfg.color.value.a * this->m_scope_anim );
		const auto alpha2 = static_cast<std::uint8_t>( cfg.secondary_color.value.a * this->m_scope_anim );
		const auto col_clear = xdraw::color{ cfg.color.value.r, cfg.color.value.g, cfg.color.value.b, 0 };
		const auto col_solid = xdraw::color{ cfg.color.value.r, cfg.color.value.g, cfg.color.value.b, alpha };
		const auto col_sec = xdraw::color{ cfg.secondary_color.value.r, cfg.secondary_color.value.g,
										   cfg.secondary_color.value.b, alpha2 };

		// Style 3: Tactical Ticks — full-screen thin lines + mil-dot rangefinder ticks
		if ( style == 3 )
		{
			const float px = std::floor( cx ) + 0.5f;
			const float py = std::floor( cy ) + 0.5f;
			const auto dim_col = col_solid.alpha( static_cast<std::uint8_t>( alpha * 0.65f ) );
			draw_list.line( 0.0f, py, px - gap, py, dim_col, thick );
			draw_list.line( px + gap, py, vp_w, py, dim_col, thick );
			draw_list.line( px, 0.0f, px, py - gap, dim_col, thick );
			draw_list.line( px, py + gap, px, vp_h, dim_col, thick );
			for ( int k = 1; k <= 6; ++k )
			{
				const float off = gap + static_cast<float>( k ) * 22.0f;
				const float tlen = ( k % 2 == 0 ) ? 6.5f : 3.5f;
				draw_list.line( px - off, py - tlen, px - off, py + tlen, col_solid, 1.0f );
				draw_list.line( px + off, py - tlen, px + off, py + tlen, col_solid, 1.0f );
				draw_list.line( px - tlen, py - off, px + tlen, py - off, col_solid, 1.0f );
				draw_list.line( px - tlen, py + off, px + tlen, py + off, col_solid, 1.0f );
			}
			if ( cfg.glow && alpha > 0 )
			{
				auto& glow = xdraw::get_glow( );
				const auto gcol = col_solid.alpha( static_cast<std::uint8_t>( alpha * cfg.glow_strength * 0.7f ) );
				glow.line( px - gap - 90.0f, py, px - gap, py, gcol, thick + 1.0f );
				glow.line( px + gap, py, px + gap + 90.0f, py, gcol, thick + 1.0f );
				glow.line( px, py - gap - 90.0f, px, py - gap, gcol, thick + 1.0f );
				glow.line( px, py + gap, px, py + gap + 90.0f, gcol, thick + 1.0f );
			}
			if ( cfg.center_dot.value )
				draw_list.circle_filled( px, py, std::max( 1.4f, thick ), col_solid );
			return;
		}

		// Style 4: Neon Brackets — sci-fi framing brackets + inner crisp ticks
		if ( style == 4 )
		{
			const float rad = std::max( 28.0f, gap + length * 0.35f );
			const float arm = std::max( 14.0f, length * 0.22f );
			auto draw_corner = [&]( float sx, float sy, xdraw::color c, float th, xdraw::draw_list& target ) {
				const float bx = cx + sx * rad;
				const float by = cy + sy * rad;
				const float pts[ 6 ]{ bx - sx * arm, by, bx, by, bx, by - sy * arm };
				target.polyline( pts, c, false, th );
			};
			if ( cfg.glow && alpha > 0 )
			{
				auto& glow = xdraw::get_glow( );
				const auto gcol = col_solid.alpha( static_cast<std::uint8_t>( alpha * cfg.glow_strength ) );
				draw_corner( -1.0f, -1.0f, gcol, thick + 1.4f, glow );
				draw_corner( 1.0f, -1.0f, gcol, thick + 1.4f, glow );
				draw_corner( -1.0f, 1.0f, gcol, thick + 1.4f, glow );
				draw_corner( 1.0f, 1.0f, gcol, thick + 1.4f, glow );
			}
			draw_corner( -1.0f, -1.0f, col_solid, thick, draw_list );
			draw_corner( 1.0f, -1.0f, col_solid, thick, draw_list );
			draw_corner( -1.0f, 1.0f, col_solid, thick, draw_list );
			draw_corner( 1.0f, 1.0f, col_solid, thick, draw_list );

			const float inner_len = std::max( 8.0f, length * 0.16f );
			draw_list.line( cx - gap - inner_len, cy, cx - gap, cy, col_sec, thick );
			draw_list.line( cx + gap, cy, cx + gap + inner_len, cy, col_sec, thick );
			draw_list.line( cx, cy - gap - inner_len, cx, cy - gap, col_sec, thick );
			draw_list.line( cx, cy + gap, cx, cy + gap + inner_len, col_sec, thick );
			if ( cfg.center_dot.value )
				draw_list.circle_filled( cx, cy, std::max( 1.5f, thick ), col_solid );
			return;
		}

		// Styles 1 (Gradient Lines) & 2 (Dual Color)
		const auto& col_start = cfg.fade_in ? col_clear : col_solid;
		const auto& col_end = ( style == 2 ) ? col_sec : col_solid;

		if ( cfg.glow && alpha > 0 )
		{
			auto& glow = xdraw::get_glow( );
			const auto glow_a = static_cast<std::uint8_t>( static_cast<float>( alpha ) * cfg.glow_strength );
			const auto glow_col = xdraw::color{ cfg.color.value.r, cfg.color.value.g, cfg.color.value.b, glow_a };
			const auto glow_end = ( style == 2 )
									  ? xdraw::color{ cfg.secondary_color.value.r, cfg.secondary_color.value.g,
													  cfg.secondary_color.value.b, glow_a }
									  : glow_col;

			const auto glow_draw_line = [ & ]( float x1, float y1, float x2, float y2 ) {
				const auto mx = ( x1 + x2 ) * 0.5f;
				const auto my = ( y1 + y2 ) * 0.5f;
				const auto gc_clear = xdraw::color{ cfg.color.value.r, cfg.color.value.g, cfg.color.value.b, 0 };
				const auto& gc_start = cfg.fade_in ? gc_clear : glow_col;
				const float pts[]{ x1, y1, mx, my, x2, y2 };
				const xdraw::color cols[]{ gc_start, glow_col, glow_end };
				glow.polyline_gradient( pts, cols, false, thick + 0.8f );
			};

			glow_draw_line( cx, cy - gap, cx, cy - gap - length );
			glow_draw_line( cx, cy + gap, cx, cy + gap + length );
			glow_draw_line( cx - gap, cy, cx - gap - length, cy );
			glow_draw_line( cx + gap, cy, cx + gap + length, cy );
		}

		const auto draw_line = [ & ]( float x1, float y1, float x2, float y2 ) {
			const auto mx = ( x1 + x2 ) * 0.5f;
			const auto my = ( y1 + y2 ) * 0.5f;
			if ( cfg.outline.value )
			{
				draw_list.line( x1, y1, x2, y2, xdraw::color{ 0, 0, 0, static_cast<std::uint8_t>( alpha * 0.75f ) },
								thick + 2.0f );
			}
			const float pts[]{ x1, y1, mx, my, x2, y2 };
			const xdraw::color cols[]{ col_start, col_solid, col_end };
			draw_list.polyline_gradient( pts, cols, false, thick );
		};

		draw_line( cx, cy - gap, cx, cy - gap - length );
		draw_line( cx, cy + gap, cx, cy + gap + length );
		draw_line( cx - gap, cy, cx - gap - length, cy );
		draw_line( cx + gap, cy, cx + gap + length, cy );
		if ( cfg.center_dot.value )
		{
			draw_list.circle_filled( cx, cy, std::max( 1.5f, thick ), col_solid );
		}
	}

	void hud::do_velocity( xdraw::draw_list& draw_list, float cx, float screen_h, const math::vector3& velocity )
	{
		const auto& cfg = settings::g_misc.m_hud.m_velocity;
		if ( !cfg.counter.value && !cfg.chart.value )
		{
			return;
		}

		const auto speed = velocity.length_2d( );
		const auto dt = xdraw::delta_time( );

		this->m_velocity_smoothed += ( speed - this->m_velocity_smoothed ) * std::min( 14.0f * dt, 1.0f );
		this->m_velocity_history[ this->m_velocity_history_head ] = this->m_velocity_smoothed;
		this->m_velocity_history_head = ( this->m_velocity_history_head + 1 ) % k_velocity_history;
		this->m_velocity_history_count = std::min( this->m_velocity_history_count + 1, k_velocity_history );

		const auto& s = xui::ctx( ).style;
		const xdraw::color accent = cfg.color;
		const auto accent_dim =
			xdraw::color{ accent.r, accent.g, accent.b, static_cast<std::uint8_t>( accent.a * 0.45f ) };
		const auto accent_fill =
			xdraw::color{ accent.r, accent.g, accent.b, static_cast<std::uint8_t>( accent.a * 0.18f ) };

		constexpr auto inner_pad{ 4.0f };
		const auto inner_r = ( s.tui_mode || s.theme_mode == 5 ) ? 0.0f : ( s.chamfer > 0.0f ? 2.0f : 6.0f );
		constexpr auto text_pad_x{ 8.0f };
		constexpr auto text_nudge{ -1.0f };
		constexpr auto section_gap{ 4.0f };

		const auto chart_w = std::clamp( cfg.chart_width.value, 120.0f, 320.0f );
		const auto chart_h = std::clamp( cfg.chart_height.value, 24.0f, 80.0f );
		const auto chart_inner_h = chart_h - inner_pad * 2.0f;
		const auto chart_inner_w = chart_w - inner_pad * 2.0f;

		char speed_buf[ 16 ]{ };
		std::snprintf( speed_buf, sizeof( speed_buf ), "%.0f", this->m_velocity_smoothed );

		const auto [ speed_vw, speed_vh ] = xdraw::measure_text( speed_buf );
		const auto [ speed_uw, speed_uh ] = xdraw::measure_text( " u/s" );
		const auto counter_pill_w = speed_vw + speed_uw + text_pad_x * 2.0f;
		const auto counter_pill_h = speed_vh + inner_pad * 2.0f;

		const auto panel_w = cfg.chart.value ? chart_w : counter_pill_w + inner_pad * 2.0f;
		const auto counter_block_h = cfg.counter.value ? counter_pill_h + inner_pad * 2.0f : 0.0f;
		const auto chart_block_h = cfg.chart.value ? chart_h : 0.0f;
		const auto stack_gap = ( cfg.counter.value && cfg.chart.value ) ? section_gap : 0.0f;
		const auto panel_h = counter_block_h + stack_gap + chart_block_h;

		const auto bottom_offset = std::clamp( cfg.bottom_offset.value, 20.0f, 220.0f );
		const auto panel_x = std::floor( cx - panel_w * 0.5f );
		const auto panel_y = std::floor( screen_h - bottom_offset - panel_h );

		draw_themed_hud_box( draw_list, panel_x, panel_y, panel_w, panel_h, s, 1.0f );

		auto content_y = panel_y;

		if ( cfg.counter.value )
		{
			const auto pill_x = std::floor( cx - counter_pill_w * 0.5f );
			const auto pill_y = content_y + inner_pad;
			draw_list.rect_filled( pill_x, pill_y, counter_pill_w, counter_pill_h, s.child_bg,
								   xdraw::corner_radius{ inner_r } );
			draw_list.text( pill_x + text_pad_x, pill_y + ( counter_pill_h - speed_vh ) * 0.5f + text_nudge, speed_buf,
							accent );
			draw_list.text( pill_x + text_pad_x + speed_vw, pill_y + ( counter_pill_h - speed_uh ) * 0.5f + text_nudge,
							" u/s", accent_dim );
			content_y += counter_block_h + stack_gap;
		}

		if ( !cfg.chart.value || this->m_velocity_history_count < 2 || chart_inner_w <= 1.0f || chart_inner_h <= 1.0f )
		{
			return;
		}

		const auto chart_x = panel_x + inner_pad;
		const auto chart_y = content_y + inner_pad;
		draw_list.rect_filled( chart_x, chart_y, chart_w - inner_pad * 2.0f, chart_inner_h, s.child_bg,
							   xdraw::corner_radius{ inner_r } );

		auto peak = 50.0f;
		for ( std::size_t i = 0; i < this->m_velocity_history_count; ++i )
		{
			peak = std::max( peak, this->m_velocity_history[ i ] );
		}

		const auto target_scale = std::ceil( std::max( peak, this->m_velocity_smoothed ) / 50.0f ) * 50.0f;
		this->m_velocity_scale += ( target_scale - this->m_velocity_scale ) * std::min( 6.0f * dt, 1.0f );
		const auto scale = std::max( this->m_velocity_scale, 50.0f );

		const auto plot_x = chart_x + inner_pad;
		const auto plot_y = chart_y + inner_pad;
		const auto plot_w = chart_inner_w - inner_pad * 2.0f;
		const auto plot_h = chart_inner_h - inner_pad * 2.0f;
		const auto baseline_y = std::floor( plot_y + plot_h );

		draw_list.line( plot_x, baseline_y, plot_x + plot_w, baseline_y, xdraw::color{ 255, 255, 255, 18 }, 1.0f,
						false );

		const auto sample_count = this->m_velocity_history_count;
		const auto step_x = plot_w / static_cast<float>( sample_count - 1 );

		std::array<float, k_velocity_history * 2> points{ };
		std::array<xdraw::color, k_velocity_history> point_colors{ };

		for ( std::size_t i = 0; i < sample_count; ++i )
		{
			const auto idx =
				( this->m_velocity_history_head + k_velocity_history - sample_count + i ) % k_velocity_history;
			const auto value = this->m_velocity_history[ idx ];
			const auto nx = plot_x + step_x * static_cast<float>( i );
			const auto ny = std::floor( plot_y + plot_h - ( value / scale ) * plot_h );

			points[ i * 2 ] = nx;
			points[ i * 2 + 1 ] = ny;
			point_colors[ i ] = accent;
		}

		for ( std::size_t i = 0; i + 1 < sample_count; ++i )
		{
			const auto x0 = points[ i * 2 ];
			const auto y0 = points[ i * 2 + 1 ];
			const auto x1 = points[ ( i + 1 ) * 2 ];
			const auto y1 = points[ ( i + 1 ) * 2 + 1 ];

			const auto fill_top = std::min( y0, y1 );
			const auto fill_h = std::max( 0.0f, baseline_y - fill_top );
			if ( fill_h > 0.0f )
			{
				const auto seg_w = std::max( 1.0f, x1 - x0 );
				draw_list.rect_filled_gradient( x0, fill_top, seg_w, fill_h, accent_fill, accent_fill,
												xdraw::color{ accent_fill.r, accent_fill.g, accent_fill.b, 0 },
												xdraw::color{ accent_fill.r, accent_fill.g, accent_fill.b, 0 } );
			}
		}

		draw_list.polyline_gradient( std::span<const float>{ points.data( ), sample_count * 2 },
									 std::span<const xdraw::color>{ point_colors.data( ), sample_count }, false, 1.5f,
									 false );

		const auto dot_x = points[ ( sample_count - 1 ) * 2 ];
		const auto dot_y = points[ ( sample_count - 1 ) * 2 + 1 ];
		draw_list.circle_filled( dot_x, dot_y, 2.0f, accent );
	}

} // namespace velocity::game
