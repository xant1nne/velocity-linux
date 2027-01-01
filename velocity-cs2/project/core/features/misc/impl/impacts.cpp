#include <core/features/misc/impacts.hpp>
#include <external/xdraw/post_process.hpp>
#include <core/features/misc/shot_logs.hpp>
#include <core/settings.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/view.hpp>
#include <utilities/addresses/event_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <format>
#include <chrono>
namespace features::misc {
	namespace {
		auto* report_hook = new hooking::dispatch;
		auto* network_report_hook = new hooking::dispatch;
		std::atomic<std::uintptr_t> report_client{ };
		std::atomic<unsigned> chat_messages{ };
		std::string chat_span( std::string_view text, bool white )
		{
			return std::format( "<font color='{}'>{}</font>", white ? "#FFFFFF" : "#CCCCCC", text );
		}
		std::string chat_escape( std::string_view text )
		{
			std::string result;
			for ( const auto ch : text )
			{
				switch ( ch )
				{
				case '&':
					result += "&amp;";
					break;
				case '<':
					result += "&lt;";
					break;
				case '>':
					result += "&gt;";
					break;
				case '\'':
					result += "&#39;";
					break;
				case '"':
					result += "&quot;";
					break;
				default:
					result += ch;
					break;
				}
			}
			return result;
		}
		struct chat_binding { std::uintptr_t storage{}, find{}, primary{}, secondary{}, print{}; };
		std::optional<chat_binding> resolve_chat()
		{
			static std::mutex mutex; static std::optional<chat_binding> cached; static auto retry=std::chrono::steady_clock::time_point{};
			std::lock_guard lock(mutex); if(cached) return cached;
			const auto now=std::chrono::steady_clock::now(); if(now<retry) return {}; retry=now+std::chrono::seconds(1);
			const auto module=memory::find_module("libclient.so"); if(!module) return {};
			const auto primary=memory::find_vtable_by_rtti(module->base,"CCSGO_HudVoiceStatus");
			const auto load=memory::resolve_in_module(*module,"48 8b 3d ? ? ? ? 48 85 ff 74 70 48 89 5d e8 48 85 db 74 4f");
			const auto voice=memory::resolve_in_module(*module,"44 8b a3 28 01 00 00");
			if(!primary || !load || !voice || load<module->base+12 || voice<module->base+0xc5) return {};
			const auto find=load-12, print=voice-0xc5;
			const auto code=[&](std::uintptr_t addr,const char* pattern,std::size_t n){ return std::any_of(module->segments.begin(),module->segments.end(),[&](const auto& seg){return seg.executable && addr>=seg.begin && addr<=seg.end && n<=seg.end-addr;}) && memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(addr),n),pattern,addr)==addr;};
			if(!code(find,"55 48 89 e5 53 48 89 fb 48 83 ec 18",12) || !code(load+0x19,"48 81 c7 58 02 00 00",7) || !code(print,"55 48 89 e5 41 57 4c 8d bd b0 f7 ff ff 41 56 41 89 d6 ba 00 08 00 00",23) || !code(voice-0x70,"41 80 3c 24 00",5) || !code(voice-0x40,"8d 48 ff 48 63 f1",6) || !code(voice+0x46,"48 8b bb 30 01 00 00 ba 20 08 00 00",12)) return {};
			const auto displacement=memory::safe_read<std::int32_t>(load+3); if(!displacement) return {};
			const auto storage=load+7+*displacement;
			if(!std::any_of(module->segments.begin(),module->segments.end(),[&](const auto& seg){return seg.writable && storage>=seg.begin && storage<=seg.end && seg.end-storage>=8;})) return {};
			const auto type=memory::safe_read<std::uintptr_t>(primary-8).value_or(0); if(!type) return {};
			std::uintptr_t secondary{};
			for(std::size_t offset=16;offset<0x600;offset+=8) {const auto candidate=primary+offset; if(memory::safe_read<std::intptr_t>(candidate-16)==-0x20 && memory::safe_read<std::uintptr_t>(candidate-8)==type) {if(secondary) return {};secondary=candidate;}}
			if(!secondary) return {};
			cached=chat_binding{storage,find,primary,secondary,print}; return cached;
		}
		bool chat_print_raw( std::string_view text )
		{
			if ( text.empty( ) || text.size( ) >= 2048 || text.find( '\0' ) != std::string_view::npos ) return false;
			const auto binding = resolve_chat( );
			if ( !binding || !memory::safe_read<std::uintptr_t>( binding->storage ).value_or( 0 ) ) return false;
			const auto element = reinterpret_cast<std::uintptr_t ( * )( const char* )>( binding->find )( "CCSGO_HudVoiceStatus" );
			if ( element < linux_event_data::hud_base_offset || memory::safe_read<std::uintptr_t>( element ) != binding->secondary ) return false;
			const auto voice = element - linux_event_data::hud_base_offset;
			if ( memory::safe_read<std::uintptr_t>( voice ) != binding->primary ) return false;
			std::string copy( text );
			const std::uint8_t flags[]{ 1, 0 };
			reinterpret_cast<void ( * )( std::uintptr_t, const char*, std::uint32_t, const std::uint8_t* )>(
				binding->print )( voice, copy.c_str( ), 0xffffffffu, flags );
			return true;
		}
		bool chat_print_velocity( const hit_data& data, std::uintptr_t /*client*/ )
		{
			return chat_print_raw( data.chat_message( ) );
		}

		const char* parse_report_hit( std::uintptr_t message, const char* bytes, void* context )
		{
			const auto original =
				reinterpret_cast<const char* ( * )( std::uintptr_t, const char*, void* )>( report_hook->original( ) );
			const auto result = original( message, bytes, context );
			if ( result )
			{
				g_impacts.on_report_hit( message, report_client.load( std::memory_order_acquire ) );
			}
			return result;
		}
	} // namespace

	bool impacts::initialize( )
	{
		if ( m_ready )
		{
			return true;
		}
		const auto attacker = systems::event_key::make( "attacker" );
		const auto userid = systems::event_key::make( "userid" );
		const auto damage = systems::event_key::make( "dmg_health" );
		const auto health = systems::event_key::make( "health" );
		const auto hitgroup = systems::event_key::make( "hitgroup" );
		const auto weapon = systems::event_key::make( "weapon" );
		if ( !attacker || !userid || !damage || !health || !hitgroup || !weapon )
		{
			return false;
		}
		constexpr const char* coordinates[]{ "x", "y", "z" };
		for ( unsigned i = 0; i < m_coordinates.size( ); ++i )
		{
			const auto key = systems::event_key::make( coordinates[ i ] );
			if ( !key )
			{
				return false;
			}
			m_coordinates[ i ] = *key;
		}
		const auto client = memory::find_module( "libclient.so" );
		if ( !client ) return false;
		// ReportHit is optional: validate the live parser and its field writes
		// separately so a changed message ABI cannot suppress game events.
		const auto report_table = memory::find_vtable_by_rtti( client->base, "CCSUsrMsg_ReportHit" );
		const auto parse = report_table ? memory::safe_read<std::uintptr_t>( report_table + 10 * 8 ).value_or( 0 ) : 0;
		auto matches = [&]( std::size_t offset, const char* pattern, std::size_t size ) {
			const auto address = parse + offset;
			if ( !parse || !std::any_of( client->segments.begin( ), client->segments.end( ), [&]( const auto& seg ) { return seg.executable && address >= seg.begin && address + size <= seg.end; } ) ) return false;
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( address ), size ), pattern, address ) == address;
		};
		if ( matches( 0x78, "41 83 cc 02 41 89 45 1c", 8 ) && matches( 0xd8, "41 83 cc 04 41 89 45 20", 8 ) &&
			 matches( 0xf9, "41 83 cc 08 41 89 45 24", 8 ) && matches( 0x15c, "41 83 cc 01 41 89 45 18", 8 ) &&
			 matches( 0x17e, "45 09 65 10", 4 ) )
		{
			report_client.store( client->base, std::memory_order_release );
			if ( !report_hook->active( ) )
				( void )report_hook->install_readonly( *client, report_table - client->base + 10 * 8, parse, reinterpret_cast<std::uintptr_t>( &parse_report_hit ) );
			// The network message uses a secondary vtable. Identify it by its
			// parser slot, offset-to-top, and the ReportHit typeinfo name.
			std::uintptr_t secondary{};
			bool ambiguous{};
			for ( const auto& seg : client->segments ) {
				if ( !seg.readable || seg.executable || seg.end - seg.begin < 128 ) continue;
				for ( auto at = ( seg.begin + 7 ) & ~std::uintptr_t( 7 ); at + 8 <= seg.end; at += 8 ) {
					std::uintptr_t value{}; std::memcpy( &value, reinterpret_cast<const void*>( at ), sizeof( value ) );
					if ( value != parse || at < seg.begin + 96 ) continue;
					const auto candidate = at - 80;
					if ( memory::safe_read<std::intptr_t>( candidate - 16 ) != -0xd0 ) continue;
					const auto info = memory::safe_read<std::uintptr_t>( candidate - 8 ).value_or( 0 );
					const auto name = info ? memory::safe_read<std::uintptr_t>( info + 8 ).value_or( 0 ) : 0;
					if ( !name || memory::read_string( name, 256 ).find( "CCSUsrMsg_ReportHit" ) == std::string::npos ) continue;
					if ( secondary && secondary != candidate ) ambiguous = true;
					secondary = candidate;
				}
			}
			if ( report_hook->active( ) && secondary && !ambiguous && !network_report_hook->active( ) )
				( void )network_report_hook->install_readonly( *client, secondary - client->base + 10 * 8, parse, reinterpret_cast<std::uintptr_t>( &parse_report_hit ) );
		}

		m_attacker = *attacker;
		m_userid = *userid;
		m_damage = *damage;
		m_health = *health;
		m_hitgroup = *hitgroup;
		m_weapon = *weapon;
		m_ready = true;
		return true;
	}
	void impacts::update( bool marker, bool effect, bool team_mode, bool hit_sound, bool death_sound, bool hit_log,
						  bool console_log, bool chat_log, bool bullet_overlay, bool bullet_sparks, bool bullet_tracers,
						  bool death_effect )
	{
		const auto local = velocity::game::latest_local_player( );
		m_local_pawn.store( local && !local->in_cinematic ? local->pawn_handle : 0, std::memory_order_release );
		m_options.store( unsigned( marker ) | ( unsigned( team_mode ) << 1 ) | ( unsigned( effect ) << 2 ) |
							 ( unsigned( hit_sound ) << 3 ) | ( unsigned( death_sound ) << 4 ) |
							 ( unsigned( hit_log ) << 5 ) | ( unsigned( console_log ) << 6 ) |
							 ( unsigned( chat_log ) << 7 ) | ( unsigned( bullet_overlay ) << 8 ) |
							 ( unsigned( bullet_sparks ) << 9 ) | ( unsigned( bullet_tracers ) << 10 ) |
							 ( unsigned( death_effect ) << 11 ) | ( unsigned( settings::g_misc.m_impacts.miss_log.value ) << 12 ),
						 std::memory_order_release );
	}
	bool impacts::push( const hitmarker& marker )
	{
		if ( !std::isfinite( marker.time ) || !std::isfinite( marker.position.x ) ||
			 !std::isfinite( marker.position.y ) || !std::isfinite( marker.position.z ) ||
			 ( marker.damage <= 0 && !( marker.precise && marker.damage == 0 && marker.local_pawn ) ) )
		{
			return false;
		}
		const auto start = m_write.fetch_add( 1, std::memory_order_relaxed );
		for ( unsigned i = 0; i < m_pending.size( ); ++i )
		{
			auto& entry = m_pending[ ( start + i ) % m_pending.size( ) ];
			unsigned empty = 0;
			if ( !entry.state.compare_exchange_strong( empty, 1, std::memory_order_acquire ) )
			{
				continue;
			}
			entry.marker = marker;
			entry.state.store( 2, std::memory_order_release );
			return true;
		}
		return false;
	}
	bool impacts::pop( hitmarker& marker )
	{
		for ( auto& entry : m_pending )
		{
			unsigned ready = 2;
			if ( !entry.state.compare_exchange_strong( ready, 3, std::memory_order_acquire ) )
			{
				continue;
			}
			marker = entry.marker;
			entry.state.store( 0, std::memory_order_release );
			return true;
		}
		return false;
	}
	bool impacts::push( const bullet_impact& impact )
	{
		const auto finite = []( const math::vector3& v ) {
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
		};
		if ( !impact.local_pawn || !std::isfinite( impact.time ) || !finite( impact.position ) ||
			 !finite( impact.eye ) )
		{
			return false;
		}
		const auto start = m_bullet_write.fetch_add( 1, std::memory_order_relaxed );
		for ( unsigned i = 0; i < m_pending_bullets.size( ); ++i )
		{
			auto& entry = m_pending_bullets[ ( start + i ) % m_pending_bullets.size( ) ];
			unsigned empty = 0;
			if ( !entry.state.compare_exchange_strong( empty, 1, std::memory_order_acquire ) )
			{
				continue;
			}
			entry.impact = impact;
			entry.impact.order = start;
			entry.state.store( 2, std::memory_order_release );
			return true;
		}
		return false;
	}
	bool impacts::pop( bullet_impact& impact )
	{
		for ( auto& entry : m_pending_bullets )
		{
			unsigned ready = 2;
			if ( !entry.state.compare_exchange_strong( ready, 3, std::memory_order_acquire ) )
			{
				continue;
			}
			impact = entry.impact;
			entry.state.store( 0, std::memory_order_release );
			return true;
		}
		return false;
	}
	bool impacts::correct_impacts( std::span<bullet_impact> impacts )
	{
		if ( impacts.empty( ) )
		{
			return false;
		}
		const auto eye = impacts.front( ).eye;
		const auto ray = impacts.back( ).position - eye;
		const auto length = std::sqrt( ray.x * ray.x + ray.y * ray.y + ray.z * ray.z );
		if ( !std::isfinite( length ) || length < .1f )
		{
			return false;
		}
		for ( const auto& impact : impacts )
		{
			if ( impact.local_pawn != impacts.front( ).local_pawn || impact.time != impacts.front( ).time ||
				 !std::isfinite( impact.position.x ) || !std::isfinite( impact.position.y ) ||
				 !std::isfinite( impact.position.z ) )
			{
				return false;
			}
		}
		const auto direction = ray * ( 1.f / length );
		for ( auto& impact : impacts )
		{
			const auto delta = impact.position - eye;
			const auto projection = delta.x * direction.x + delta.y * direction.y + delta.z * direction.z;
			if ( !std::isfinite( projection ) )
			{
				return false;
			}
			impact.position = eye + direction * std::max( projection, 0.f );
			if ( !std::isfinite( impact.position.x ) || !std::isfinite( impact.position.y ) ||
				 !std::isfinite( impact.position.z ) )
			{
				return false;
			}
		}
		return true;
	}
	void impacts::on_bullet_impact( void* event, std::uintptr_t client )
	{
		const auto pawn_handle = m_local_pawn.load( std::memory_order_acquire );
		if ( !m_ready || !client || !pawn_handle ||
			 !( m_options.load( std::memory_order_acquire ) & ( 256 | 512 | 1024 ) ) )
		{
			return;
		}
		const systems::game_event data( event, velocity::game::current_event_vtable( ) );
		const auto controller = data.get_controller( m_userid );
		const auto* layout = velocity::game::current_player_bindings( );
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		const auto self = local && entities ? entities->by_handle( local->controller_handle ) : std::nullopt;
		const auto pawn = entities ? entities->by_handle( pawn_handle ) : std::nullopt;
		if ( !layout || !self || self->object != controller || !local || local->pawn_handle != pawn_handle || !pawn ||
			 memory::safe_read<std::uintptr_t>( controller ) != layout->controller_vtable ) return;
		const auto eye = velocity::game::read_eye_position( *pawn );
		const auto time = local->current_time;
		if ( !eye || !time ) return;
		const math::vector3 position{ data.get_float( m_coordinates[ 0 ], NAN ),
									  data.get_float( m_coordinates[ 1 ], NAN ),
									  data.get_float( m_coordinates[ 2 ], NAN ) };
		( void )push( bullet_impact{ position, *eye, *time, pawn_handle } );
	}
	void impacts::on_report_hit( std::uintptr_t message, std::uintptr_t client )
	{
		if ( !( m_options.load( std::memory_order_acquire ) & 1 ) || !client )
		{
			return;
		}
		const auto pawn = m_local_pawn.load( std::memory_order_acquire );
		const auto fields = memory::safe_read<std::uint32_t>( message + linux_event_data::report_fields_offset );
		if ( !pawn || !fields || ( *fields & 7 ) != 7 )
		{
			return;
		}
		const auto position = memory::safe_read<math::vector3>( message + linux_event_data::report_position_offset );
		const auto local = velocity::game::latest_local_player( );
		const auto time = local ? local->current_time : std::nullopt;
		if ( position && time ) ( void )push( { *position, *time, 0, pawn, false, false, false, false, true } );
	}
	bool impacts::match_position( hitmarker& marker, std::span<hitmarker> reports )
	{
		if ( marker.precise || marker.damage <= 0 || !marker.local_pawn )
		{
			return false;
		}
		hitmarker* best{ };
		float best_time = .5f, best_distance = 128.f * 128.f;
		for ( auto& report : reports )
		{
			const auto delta = std::abs( marker.time - report.time );
			const auto offset = marker.position - report.position;
			const auto distance = offset.x * offset.x + offset.y * offset.y + offset.z * offset.z;
			if ( report.precise && report.damage == 0 && report.local_pawn == marker.local_pawn && delta < .5f &&
				 distance < 128.f * 128.f &&
				 ( delta < best_time || ( delta == best_time && distance < best_distance ) ) )
			{
				best = &report;
				best_time = delta;
				best_distance = distance;
			}
		}
		if ( !best )
		{
			return false;
		}
		marker.position = best->position;
		marker.precise = true;
		best->local_pawn = 0;
		return true;
	}
	const char* hit_data::hitgroup_name( ) const
	{
		constexpr const char* names[]{ "body",		"head",		"chest",	 "stomach", "left arm",
									   "right arm", "left leg", "right leg", "neck" };
		return hitgroup >= 0 && hitgroup < 9 ? names[ hitgroup ] : "body";
	}
	std::string hit_data::message( ) const
	{
		const std::string_view player( name.data( ), strnlen( name.data( ), name.size( ) ) );
		if ( weapon == weapon_type::taser )
		{
			return std::format( "zapped the fuck out of {}", player );
		}
		if ( weapon == weapon_type::knife )
		{
			return std::format( "knifed {} for {} ({} remaining)", player, damage, health );
		}
		auto result = std::format( "hit {} for {} in {} ({} remaining)", player, damage, hitgroup_name( ), health );
		if ( expected_hitgroup >= 0 ) result += std::format( ", {} was expected ({})", velocity::game::hitgroup_to_name( expected_hitgroup ), expected_reason );
		return result;
	}
	unsigned impacts::chat_test_messages( )
	{
		return chat_messages.load( std::memory_order_acquire );
	}
	bool impacts::print_chat_html( std::string_view html )
	{
		return chat_print_raw( html );
	}
	std::string hit_data::chat_message( ) const
	{
		static const auto prefix = [] {
			std::string label;
			constexpr std::string_view name = "[velocity]";
			for ( unsigned i = 0; i < name.size( ); ++i )
			{
				const float t = float( i ) / float( name.size( ) - 1 );
				label += std::format( "<font color='#{:02X}{:02X}{:02X}'>{}</font>",
									  static_cast<std::uint8_t>( 130.f + 70.f * t ),
									  static_cast<std::uint8_t>( 160.f + 60.f * t ),
									  static_cast<std::uint8_t>( 240.f + 15.f * t ), name[ i ] );
			}
			return label + " " + chat_span( "- ", false );
		}( );
		const auto player =
			chat_span( chat_escape( std::string_view( name.data( ), strnlen( name.data( ), name.size( ) ) ) ), true );
		if ( weapon == weapon_type::taser )
		{
			return prefix + chat_span( "zapped the fuck out of ", false ) + player;
		}
		const auto start = weapon == weapon_type::knife ? "knifed " : "hit ";
		auto text = prefix + chat_span( start, false ) + player + chat_span( " for ", false ) +
					chat_span( std::to_string( damage ), true );
		if ( weapon != weapon_type::knife )
		{
			text += chat_span( " in ", false ) + chat_span( hitgroup_name( ), true );
		}
		text += chat_span( std::format( " ({} remaining)", health ), false );
		if ( expected_hitgroup >= 0 ) text += chat_span( std::format( ", {} was expected ({})", velocity::game::hitgroup_to_name( expected_hitgroup ), expected_reason ), false );
		return text;
	}
	hit_data impacts::make_hit_data( std::string_view name, int damage, int health, int hitgroup,
									 std::string_view weapon )
	{
		hit_data data;
		data.time = std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
		if ( name.empty( ) )
		{
			name = "unknown";
		}
		auto length = std::min( name.size( ), data.name.size( ) - 1 );
		while ( length < name.size( ) && length && ( static_cast<unsigned char>( name[ length ] ) & 0xc0 ) == 0x80 )
		{
			--length;
		}
		for ( std::size_t i = 0; i < length; ++i )
		{
			const auto ch = static_cast<unsigned char>( name[ i ] );
			data.name[ i ] = ch < 32 || ch == 127 ? ' ' : ch >= 'A' && ch <= 'Z' ? ch + ( 'a' - 'A' ) : ch;
		}
		data.damage = damage;
		data.health = std::max( 0, health );
		data.hitgroup = hitgroup;
		if ( weapon.starts_with( "weapon_" ) )
		{
			weapon.remove_prefix( 7 );
		}
		data.weapon = weapon.starts_with( "knife" ) || weapon == "bayonet" ? hit_data::weapon_type::knife
					  : weapon == "taser"								   ? hit_data::weapon_type::taser
																		   : hit_data::weapon_type::gun;
		return data;
	}
	void impacts::on_player_hurt( void* event, std::uintptr_t client )
	{
		const auto options = m_options.load( std::memory_order_acquire );
		const bool want_shockwave = settings::g_misc.m_post_process.kill_shockwave.enabled.value;
		if ( !m_ready || !client )
		{
			return;
		}
		const systems::game_event data( event, velocity::game::current_event_vtable( ) );
		const auto attacker = data.get_controller( m_attacker );
		const auto victim = data.get_controller( m_userid );
		const auto* layout = velocity::game::current_player_bindings( );
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		if ( !attacker || !victim || attacker == victim || !layout || !local || !entities ||
			 memory::safe_read<std::uintptr_t>( attacker ) != layout->controller_vtable ||
			 memory::safe_read<std::uintptr_t>( victim ) != layout->controller_vtable ) return;
		const auto self = entities->by_handle( local->controller_handle );
		if ( !self || self->object != attacker ) return;
		const auto local_pawn = std::optional<std::uint32_t>( local->pawn_handle );
		const auto victim_pawn = memory::safe_read<std::uint32_t>( victim + layout->pawn_handle );
		const auto pawn = victim_pawn ? entities->by_handle( *victim_pawn ) : std::nullopt;
		if ( !pawn || memory::safe_read<std::uintptr_t>( pawn->object ) != layout->pawn_vtable ) return;
		const auto damage = data.get_int( m_damage );
		const auto shot_result = g_shot_logs.hurt( pawn->object, data.get_int( m_hitgroup ), damage, data.get_int( m_health, -1 ) );
		if ( !( options & ( 61 | 2048 | 4096 ) ) && !want_shockwave ) return;
		const auto victim_team = memory::safe_read<std::uint8_t>( pawn->object + layout->team );
		if ( !victim_team || ( ( options & 2 ) && local->team == *victim_team ) ) return;
		const auto node = memory::safe_read<std::uintptr_t>( pawn->object + layout->scene ).value_or( 0 );
		const auto origin = node ? memory::safe_read<math::vector3>( node + layout->origin ) : std::nullopt;
		const auto eye = velocity::game::read_eye_position( *pawn );
		const auto time = local->current_time;
		if ( !time ) return;
		const bool show_marker = ( options & 1 ) && origin && eye;
		const auto position = show_marker ? *origin + ( *eye - *origin ) * .75f : math::vector3{ };
		const bool is_kill = data.get_int( m_health, 1 ) <= 0;
		const bool play_death_sound = bool( options & 16 ) && is_kill;
		const bool play_hit_sound = bool( options & 8 ) && !play_death_sound;
		hitmarker marker{ position,
						  *time,
						  damage,
						  *local_pawn,
						  show_marker,
						  bool( options & 4 ),
						  play_hit_sound,
						  play_death_sound };
		marker.victim_pawn = *victim_pawn;
		marker.death_effect = ( options & 2048 ) && is_kill;
		if ( marker.death_effect )
		{
			// Capture this victim now. The pawn may be gone by the time the bolt arrives.
			marker.strike_target = origin;
		}
		if ( is_kill && want_shockwave )
		{
			xdraw::trigger_kill_shockwave( );
		}
		marker.show_log = options & 32;
		marker.console_log = options & 64;
		if ( marker.show_log )
		{
			const auto name = memory::safe_read<std::uintptr_t>( victim + layout->name ).value_or( 0 );
			const auto weapon = reinterpret_cast<std::uintptr_t>( data.get_string( m_weapon ) );
			marker.data = make_hit_data( memory::read_string( name, 127 ), damage, data.get_int( m_health ),
										 data.get_int( m_hitgroup ), memory::read_string( weapon, 64 ) );
			marker.data.expected_hitgroup = shot_result.expected;
			marker.data.expected_reason = shot_result.reason;
			if ( ( options & 128 ) && m_local_pawn.load( std::memory_order_acquire ) == *local_pawn )
			{
				( void )chat_print_velocity( marker.data, client );
			}
		}
		( void )push( marker );
	}
} // namespace features::misc
