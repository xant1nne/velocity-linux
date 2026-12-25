
// ================================================================================
// Telegram Hub: @imguisource_bot / ImGui Source @ImGui_Source_FIXNEY / shit src 🧨 @il2cpp_src
// ================================================================================

#include <core/systems/materials.hpp>
#include <core/features/esp/glow.hpp>
#include <core/features/misc/dlight.hpp>
#include <core/features/misc/other.hpp>
#include <core/features/misc/clantag_state.hpp>
#include <core/features/world/world.hpp>
#include <core/systems/events.hpp>
#include <core/systems/sound.hpp>
#include <core/systems/particles.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/schemas.hpp>
#include <core/settings.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/debug_log.hpp>
#include <chrono>
#include <algorithm>
#include <cstring>
#include <atomic>
#include <cstdio>
#include <cstdlib>
namespace features::misc {
	namespace {
		std::atomic<unsigned> requested_autobuy{ };
		std::atomic<unsigned> pending_autobuy{ };
		name_changer names;
		std::array<char, 512> name_command{ };
		std::atomic<bool> name_change_pending{ };
		std::atomic<bool> hide_native_clantag{ };
		velocity::game::convar_ref name_variable;

		struct clan_binding { std::uintptr_t get{}, set{}; };
		std::optional<clan_binding> discover_clan_binding( )
		{
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return {};
			// These are the native functions registered for the two MyPersonaAPI
			// methods. Validate both the registration and the native ABIs.
			const auto setter = memory::resolve_in_module( *module,
				"55 48 89 e5 41 57 41 56 41 55 41 54 53 89 f3 48 83 ec 68 e8 ? ? ? ? 48 85 c0 74 ? e8 ? ? ? ? 8b 90 ? ? ? ? 85 d2" );
			const auto getter = memory::resolve_in_module( *module,
				"55 48 89 e5 53 48 83 ec 08 e8 ? ? ? ? 48 8b 80 ? ? ? ? 48 85 c0 74 ? 48 8b 78 68 e8 ? ? ? ? 48 85 c0 74 ? 8b 40 40" );
			if ( !setter || !getter ) return {};
			const auto registrations = memory::find_patterns( *module,
				"48 89 d9 31 d2 48 8d 35 ? ? ? ? 48 8d 3d ? ? ? ? e8 ? ? ? ? 48 89 d9 31 d2 48 8d 35 ? ? ? ? 48 8d 3d ? ? ? ? e8 ? ? ? ?" );
			const auto target = []( std::uintptr_t lea ) -> std::uintptr_t {
				const auto displacement = memory::safe_read<std::int32_t>( lea + 3 );
				return displacement ? lea + 7 + *displacement : 0;
			};
			unsigned matches = 0;
			for ( const auto registration : registrations )
			{
				if ( target( registration + 5 ) == setter && target( registration + 29 ) == getter &&
					 memory::read_string( target( registration + 12 ), 64 ) == "SetMyClanId32BitEquipped" &&
					 memory::read_string( target( registration + 36 ), 64 ) == "GetMyClanId32BitEquipped" ) ++matches;
			}
			if ( matches != 1 ) return {};
			return clan_binding{ getter, setter };
		}

		void update_native_clantag( )
		{
			using clock = std::chrono::steady_clock;
			static std::optional<clan_binding> binding;
			static auto retry_discovery = clock::time_point{};
			static clantag_state state;
			static bool discovery_reported{};
			static std::optional<std::uint32_t> previous;
			const bool enabled = hide_native_clantag.load( std::memory_order_acquire );
			const auto now = clock::now( );
			if ( !binding && enabled && now >= retry_discovery )
			{
				retry_discovery = now + std::chrono::seconds( 5 );
				binding = discover_clan_binding( );
				if ( binding || !discovery_reported )
				{
					velocity::debug::log( "[clantag] native binding %s", binding ? "ready" : "unavailable" );
					discovery_reported = true;
				}
			}
			if ( !binding || !state.needs_poll( enabled ) ) return;
			const auto current = memory::call<std::uint32_t>( binding->get, std::uintptr_t{} );
			if ( !previous || *previous != current )
			{
				velocity::debug::log( "[clantag] equipped group=%u enabled=%d", current, int( enabled ) );
				previous = current;
			}
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>( now.time_since_epoch( ) ).count( );
			if ( const auto request = state.update( enabled, current, std::uint64_t( ms ) ) )
			{
				velocity::debug::log( "[clantag] requesting group=%u", *request );
				memory::call<void>( binding->set, std::uintptr_t{}, *request );
			}
		}
		struct alpha_binding { std::uintptr_t setter{}, property_table{}; std::uint32_t color{}, property{}; };
		std::optional<alpha_binding> discover_alpha()
		{
			const auto module = memory::find_module("libclient.so");
			if (!module) return {};
			const auto color = systems::schemas::try_lookup("C_BaseModelEntity", fnv1a::runtime_hash("m_clrRender"));
			const auto property = systems::schemas::try_lookup("C_BaseModelEntity", fnv1a::runtime_hash("m_pClientAlphaProperty"));
			const auto table = memory::find_vtable_by_rtti(module->base, "CClientAlphaProperty");
			const auto setter = memory::resolve_in_module(*module, "40 38 b7 ? ? ? ? 0f 84 ? ? ? ? 55 48 89 e5 41 54 53 48 89 fb 48 83 ec ? 40 88 b7 ? ? ? ? 40 0f b6 f6 48 8b bf ? ? ? ? 48 8b 07 ff 50 20");
			if (!color || !property || !table || !setter || *color > UINT32_MAX-3) return {};
			const auto cmp=memory::safe_read<std::uint32_t>(setter+3), write=memory::safe_read<std::uint32_t>(setter+30), prop=memory::safe_read<std::uint32_t>(setter+41);
			if (!cmp || !write || !prop || *cmp != *color+3 || *write != *cmp || *prop != *property) return {};
			const auto method=memory::safe_read<std::uintptr_t>(table+4*8).value_or(0);
			if (!std::any_of(module->segments.begin(),module->segments.end(),[&](const auto& s) { return s.executable && method>=s.begin && method<s.end; })) return {};
			return alpha_binding{setter,table,*color,*property};
		}
		void update_local_alpha()
		{
			using namespace velocity::game;
			const auto& cfg=settings::g_esp.m_local_alpha;
			const auto local=latest_local_player();
			const auto entities=runtime_entities();
			const auto* player=current_player_bindings();
			static std::optional<alpha_binding> binding;
			static auto retry=std::chrono::steady_clock::time_point{};
			static std::uint32_t saved_handle=0xffffffff;
			static std::uintptr_t saved_object{}, saved_identity{};
			static std::uint8_t saved_alpha{}, applied_alpha{};
			const bool wanted=cfg.enabled.value && local && local->alive() && (!cfg.only_scoped.value || local->scoped);
			if (!binding && wanted && std::chrono::steady_clock::now()>=retry) { retry=std::chrono::steady_clock::now()+std::chrono::seconds(1); binding=discover_alpha(); }
			if (!binding || !entities || !player) return;
			const auto valid=[&](const entity_record& e) {
				if (memory::safe_read<std::uintptr_t>(e.object)!=player->pawn_vtable) return false;
				const auto prop=memory::safe_read<std::uintptr_t>(e.object+binding->property).value_or(0);
				return prop && memory::safe_read<std::uintptr_t>(prop)==binding->property_table;
			};
			const auto restore=[&] {
				const auto old=entities->by_handle(saved_handle);
				if (old && old->object==saved_object && old->identity==saved_identity && valid(*old) && memory::safe_read<std::uint8_t>(old->object+binding->color+3)==applied_alpha)
					reinterpret_cast<void(*)(std::uintptr_t,std::uint8_t)>(binding->setter)(old->object,saved_alpha);
				saved_handle=0xffffffff;
			};
			if (saved_handle!=0xffffffff && (!wanted || !local || local->pawn_handle!=saved_handle)) restore();
			if (!wanted || !local) return;
			const auto pawn=entities->by_handle(local->pawn_handle);
			if (!pawn || !valid(*pawn)) return;
			if (saved_handle!=0xffffffff && (pawn->object!=saved_object || pawn->identity!=saved_identity)) restore();
			const auto current=memory::safe_read<std::uint8_t>(pawn->object+binding->color+3);
			if (!current || !std::isfinite(cfg.opacity.value)) return;
			if (saved_handle==0xffffffff) { saved_handle=pawn->handle; saved_object=pawn->object; saved_identity=pawn->identity; saved_alpha=*current; }
			else if (*current!=applied_alpha) saved_alpha=*current;
			applied_alpha=std::uint8_t(std::clamp(cfg.opacity.value,0.f,1.f)*255.f);
			if (*current!=applied_alpha) reinterpret_cast<void(*)(std::uintptr_t,std::uint8_t)>(binding->setter)(pawn->object,applied_alpha);
		}
	} // namespace
	std::string autobuy_command( const autobuy_options& cfg )
	{
		if ( !cfg.enabled )
		{
			return { };
		}
		std::string command;
		switch ( cfg.primary_weapon )
		{
		case 1:
			command += "buy ak47; buy m4a1; ";
			break;
		case 2:
			command += "buy sg556; buy aug; ";
			break;
		case 3:
			command += "buy ssg08; ";
			break;
		case 4:
			command += "buy awp; ";
			break;
		case 5:
			command += "buy g3sg1; buy scar20; ";
			break;
		}
		if ( cfg.armor )
		{
			command += "buy vesthelm; buy vest; ";
		}
		if ( cfg.taser )
		{
			command += "buy taser; ";
		}
		if ( cfg.defuser )
		{
			command += "buy defuser; ";
		}
		switch ( cfg.secondary_weapon )
		{
		case 1:
			command += "buy elite; ";
			break;
		case 2:
			command += "buy fiveseven; buy tec9; ";
			break;
		case 3:
			command += "buy deagle; ";
			break;
		case 4:
			command += "buy revolver; ";
			break;
		}
		static constexpr const char* grenades[]{ "buy molotov; buy incgrenade; ", "buy hegrenade; ",
												 "buy smokegrenade; ", "buy flashbang; ", "buy decoy; " };
		for ( std::size_t i = 0; i < cfg.grenades.size( ); ++i )
		{
			if ( cfg.grenades[ i ] )
			{
				command += grenades[ i ];
			}
		}
		return command;
	}
	void other::update_autobuy( const autobuy_options& cfg, bool ready )
	{
		unsigned bits = ( cfg.enabled ? 1u : 0u ) | ( ready ? 1u << 15 : 0u );
		if ( cfg.primary_weapon >= 1 && cfg.primary_weapon <= 5 )
		{
			bits |= unsigned( cfg.primary_weapon ) << 1;
		}
		if ( cfg.secondary_weapon >= 1 && cfg.secondary_weapon <= 4 )
		{
			bits |= unsigned( cfg.secondary_weapon ) << 4;
		}
		bits |= ( cfg.armor ? 1u << 7 : 0 ) | ( cfg.taser ? 1u << 8 : 0 ) | ( cfg.defuser ? 1u << 9 : 0 );
		for ( std::size_t i = 0; i < cfg.grenades.size( ); ++i )
		{
			if ( cfg.grenades[ i ] )
			{
				bits |= 1u << ( 10 + i );
			}
		}
		requested_autobuy.store( bits, std::memory_order_release );
	}

	std::string name_changer::update( const name_changer_options& cfg, std::uint32_t controller,
									  std::string_view current_name, std::uint64_t milliseconds )
	{
		if ( !controller )
		{
			return { };
		}
		std::string display_name;
		if ( !cfg.clantag && !cfg.override_name )
		{
			if ( !m_active )
			{
				if ( m_restoring && current_name == m_original_name )
				{
					m_restoring = false;
					m_original_name.clear( );
				}
				return { };
			}
			display_name = m_original_name;
			m_active = false;
			m_restoring = true;
			m_controller = 0;
			m_last_sent_name.clear( );
		}
		else
		{
			if ( !m_active )
			{
				if ( !m_restoring )
				{
					if ( current_name.empty( ) || current_name.size( ) > 127 )
					{
						return { };
					}
					m_original_name = current_name;
				}
				m_restoring = false;
				m_active = true;
			}
			if ( m_controller != controller )
			{
				m_controller = controller;
				m_last_sent_name.clear( );
			}
			display_name =
				cfg.override_name && !cfg.name.empty( ) && cfg.name.size( ) <= 127 ? cfg.name : m_original_name;
			if ( cfg.clantag )
			{
				const std::string base_tag = !cfg.clantag_text.empty( ) ? cfg.clantag_text.substr( 0, 24 ) : std::string{ "velocity" };
				const float speed = std::clamp( cfg.clantag_speed, 0.25f, 3.0f );
				const auto step_ms = std::max<std::uint64_t>( 60, static_cast<std::uint64_t>( 250.0f / speed ) );
				const auto step = milliseconds / step_ms;
				const auto len = base_tag.size( );
				std::string visible;

				switch ( std::clamp( cfg.clantag_anim, 0, 5 ) )
				{
				case 0: // static
					visible = base_tag;
					break;
				case 1: // typewriter
				{
					const auto cycle = std::max<std::size_t>( 1, len * 2 );
					const auto phase = step % cycle;
					visible = base_tag.substr( 0, phase <= len ? phase : cycle - phase );
					break;
				}
				case 2: // marquee scroll
				{
					const std::string padded = base_tag + "   ";
					const auto plen = padded.size( );
					const auto off = step % plen;
					visible.reserve( len );
					for ( std::size_t i = 0; i < len; ++i )
					{
						visible.push_back( padded[ ( off + i ) % plen ] );
					}
					break;
				}
				case 3: // cyber glitch reveal
				{
					constexpr std::string_view glyphs{ "#$%@!*+~^?" };
					const auto cycle = len + 6;
					const auto phase = step % cycle;
					visible = base_tag;
					if ( phase < len )
					{
						for ( std::size_t i = phase; i < len; ++i )
						{
							const auto h = ( step * 31u + i * 17u ) % glyphs.size( );
							visible[ i ] = glyphs[ h ];
						}
					}
					break;
				}
				case 4: // wave case
				{
					visible = base_tag;
					const auto idx = step % std::max<std::size_t>( 1, len );
					for ( std::size_t i = 0; i < len; ++i )
					{
						const unsigned char ch = static_cast<unsigned char>( visible[ i ] );
						visible[ i ] = ( i == idx ) ? static_cast<char>( std::toupper( ch ) )
													: static_cast<char>( std::tolower( ch ) );
					}
					break;
				}
				case 5: // bounce (pad left-right)
				default:
				{
					constexpr std::size_t pad_max = 4;
					const auto cycle = pad_max * 2;
					const auto phase = step % cycle;
					const auto left_pad = phase <= pad_max ? phase : cycle - phase;
					visible = std::string( left_pad, ' ' ) + base_tag + std::string( pad_max - left_pad, ' ' );
					break;
				}
				}

				if ( !visible.empty( ) )
				{
					display_name = cfg.clantag_brackets ? ( "[" + visible + "] " + display_name )
														: ( visible + " " + display_name );
				}
			}
			if ( display_name == m_last_sent_name )
			{
				return { };
			}
			m_last_sent_name = display_name;
		}
		std::erase_if( display_name, []( char ch ) { return ch == '\0' || ch == '\n' || ch == '\r'; } );
		return display_name;
	}
	void other::update_name_changer( const name_changer_options& cfg )
	{
		if ( hide_native_clantag.exchange( cfg.clantag, std::memory_order_acq_rel ) != cfg.clantag )
			velocity::debug::log( "[clantag] preference enabled=%d", int( cfg.clantag ) );
		if ( name_change_pending.load( std::memory_order_acquire ) )
		{
			return;
		}
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		const auto* player = velocity::game::current_player_bindings( );
		if ( !local || !entities || !player )
		{
			return;
		}
		const auto controller = entities->by_handle( local->controller_handle );
		if ( !controller || memory::safe_read<std::uintptr_t>( controller->object ) != player->controller_vtable )
		{
			return;
		}
		const auto address =
			memory::safe_read<std::uintptr_t>(
				controller->object + player->name )
				.value_or( 0 );
		const auto current_name = memory::read_string( address, 127 );
		const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
									  std::chrono::steady_clock::now( ).time_since_epoch( ) )
									  .count( );
		name_variable = velocity::game::player_name_convar( );
		if ( !name_variable.flags( ) )
		{
			return;
		}
		const auto command = names.update( cfg, controller->handle, current_name, milliseconds );
		if ( command.empty( ) || command.size( ) >= name_command.size( ) )
		{
			return;
		}
		std::memcpy( name_command.data( ), command.c_str( ), command.size( ) + 1 );
		name_change_pending.store( true, std::memory_order_release );
	}
	void other::on_round_start( )
	{
		on_round_end( );
		const auto bits = requested_autobuy.load( std::memory_order_acquire );
		pending_autobuy.store( bits & 1 ? bits : 0, std::memory_order_release );
	}
	void other::poll_native_clantag( )
	{
		update_native_clantag( );
	}
	void other::on_frame_stage_notify( )
	{
		update_local_alpha();
		features::misc::poll_dlight( );
		features::esp::poll_glow( );
		poll_killfeed( );
		systems::materials::poll( );
		systems::sound::poll( );
		systems::particles::poll( );
		features::world::g_weather.on_frame_stage_notify( );
		if ( name_change_pending.load( std::memory_order_acquire ) &&
			 velocity::game::set_player_name( name_variable, name_command.data( ) ) )
		{
			name_change_pending.store( false, std::memory_order_release );
		}
		const auto requested = requested_autobuy.load( std::memory_order_acquire );
		if ( !( requested & 1 ) )
		{
			pending_autobuy.store( 0, std::memory_order_release );
			return;
		}
		if ( !( requested & ( 1u << 15 ) ) )
		{
			return;
		}
		const auto bits = pending_autobuy.exchange( 0, std::memory_order_acq_rel );
		if ( !bits )
		{
			return;
		}
		autobuy_options cfg{ bool( bits & 1 ),			 int( ( bits >> 1 ) & 7 ),	 int( ( bits >> 4 ) & 7 ),
							 bool( bits & ( 1u << 7 ) ), bool( bits & ( 1u << 8 ) ), bool( bits & ( 1u << 9 ) ) };
		for ( std::size_t i = 0; i < cfg.grenades.size( ); ++i )
		{
			cfg.grenades[ i ] = bits & ( 1u << ( 10 + i ) );
		}
		const auto command = autobuy_command( cfg );
		for ( std::size_t start = 0, end = command.find( ';' ); end != std::string::npos;
			  start = end + 1, end = command.find( ';', start ) )
		{
			while ( start < end && command[ start ] == ' ' )
			{
				++start;
			}
			if ( start < end )
			{
				( void )velocity::game::execute_server_command( command.substr( start, end - start ) );
			}
		}
	}
} // namespace features::misc
