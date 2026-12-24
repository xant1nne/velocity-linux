
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#include <core/features/misc/other.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/debug_log.hpp>
#include <memory>
#include <core/systems/events.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/addresses/event_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <chrono>

namespace features::misc {

	namespace {
		std::atomic<unsigned> killfeed_options{ };
		std::atomic<bool> clear_pending{ };
		struct killfeed_binding { std::uintptr_t hud_storage{}, hud_find{}, primary{}, secondary{}, event{}, clear{}, lifetime_symbol{}, hidden_symbol{}; };
		std::atomic<std::shared_ptr<const killfeed_binding>> bindings;
		auto* notice_hook = new hooking::dispatch;
		std::uintptr_t death_hud( const killfeed_binding& data )
		{
			if ( !memory::safe_read<std::uintptr_t>( data.hud_storage ).value_or( 0 ) ) return 0;
			const auto element = reinterpret_cast<std::uintptr_t ( * )( const char* )>( data.hud_find )( "CCSGO_HudDeathNotice" );
			if ( element < linux_event_data::hud_base_offset || memory::safe_read<std::uintptr_t>( element ) != data.secondary ) return 0;
			const auto hud = element - linux_event_data::hud_base_offset;
			return memory::safe_read<std::uintptr_t>( hud ) == data.primary ? hud : 0;
		}
		void death_event( std::uintptr_t listener, std::uintptr_t event )
		{
			const auto current = bindings.load( std::memory_order_acquire );
			bool own_kill = false;
			if ( current && ( killfeed_options.load( std::memory_order_acquire ) & 1 ) )
			{
				const auto local = velocity::game::latest_local_player( );
				const auto entities = velocity::game::runtime_entities( );
				const auto owner = local && entities ? entities->by_handle( local->controller_handle ) : std::nullopt;
				const auto attacker_key = systems::event_key::make( "attacker" ), victim_key = systems::event_key::make( "userid" );
				const auto* player = velocity::game::current_player_bindings( );
				const systems::game_event data( reinterpret_cast<void*>( event ), velocity::game::current_event_vtable( ) );
				if ( owner && player && attacker_key && victim_key && memory::safe_read<std::uintptr_t>( owner->object ) == player->controller_vtable )
				{
					const auto attacker = data.get_controller( *attacker_key ), victim = data.get_controller( *victim_key );
					own_kill = attacker == owner->object && victim && victim != attacker;
				}
			}
			if ( const auto original = reinterpret_cast<death_notice_fn>( notice_hook->original( ) ) )
			{
				create_death_notice( listener, event, own_kill, original );
			}
		}
	} // namespace

	void create_death_notice( std::uintptr_t listener, std::uintptr_t event, bool own_kill, death_notice_fn original )
	{
		if ( !original ) return;
		const auto address = listener >= linux_event_data::hud_base_offset ? listener - linux_event_data::hud_base_offset + linux_event_data::death_lifetime_offset : 0;
		const auto lifetime = own_kill ? memory::safe_read<float>( address ) : std::nullopt;
		// Native creation copies lifetime into this row; other rows retain their normal expiry.
		const bool changed = lifetime && std::isfinite( *lifetime ) && *lifetime >= 0 && memory::safe_write( address, 1000.f );
		original( listener, event );
		if ( changed ) ( void )memory::safe_write( address, *lifetime );
	}
	void other::update_killfeed( bool preserve, bool auto_clear )
	{
		killfeed_options.store( unsigned( preserve ) | ( unsigned( auto_clear ) << 1 ), std::memory_order_release );
		if ( notice_hook->active( ) || ( !preserve && !clear_pending.load( std::memory_order_acquire ) ) ) return;
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now();
		if ( now < retry ) return;
		retry = now + std::chrono::seconds(1);
		const auto client = memory::find_module( "libclient.so" );
		if ( !client ) return;
		const auto primary = memory::find_vtable_by_rtti( client->base, "CCSGO_HudDeathNotice" );
		const auto load = memory::resolve_in_module( *client, "48 8b 3d ? ? ? ? 48 85 ff 74 70 48 89 5d e8 48 85 db 74 4f" );
		const auto clear = memory::resolve_in_module( *client, "55 48 89 e5 41 55 41 54 53 31 db 48 83 ec 08 4c 8b 6f 58" );
		const auto lifetime = memory::resolve_in_module( *client, "0f b7 35 ? ? ? ? f3 0f 10 40 70" );
		const auto hidden = memory::resolve_in_module( *client, "48 8b 00 ff 50 48 0f b7 35 ? ? ? ? 48 8b 78 08 49 89 c7" );
		if ( !primary || !load || !clear || !lifetime || !hidden || load < client->base + 12 ) return;
		const auto code = [&]( std::uintptr_t addr, const char* pattern, std::size_t size ) {
			if ( !std::any_of( client->segments.begin(), client->segments.end(), [&]( const auto& seg ) { return seg.executable && addr >= seg.begin && addr <= seg.end && size <= seg.end - addr; } ) ) return false;
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>(addr), size ), pattern, addr ) == addr;
		};
		const auto find = load - 12;
		if ( !code( find, "55 48 89 e5 53 48 89 fb 48 83 ec 18", 12 ) || !code( load + 0x19, "48 81 c7 58 02 00 00", 7 ) || !code( load + 0x42, "48 8b 91 68 02 00 00", 7 ) || !code( clear + 0x5d, "e8 ? ? ? ?", 5 ) ) return;
		const auto rip = [](std::uintptr_t addr, std::size_t offset, std::size_t length) {
			const auto d = memory::safe_read<std::int32_t>(addr+offset);
			return d ? addr + length + *d : std::uintptr_t{};
		};
		const auto storage = rip(load,3,7), lifetime_symbol = rip(lifetime,3,7), hidden_symbol = rip(hidden+6,3,7);
		const auto writable = [&](std::uintptr_t address, std::size_t size) { return std::any_of( client->segments.begin(),client->segments.end(),[&](const auto& seg) { return seg.writable && address >= seg.begin && address <= seg.end && size <= seg.end-address; } ); };
		if ( !writable(storage,8) || !writable(lifetime_symbol,2) || !writable(hidden_symbol,2) ) return;
		const auto typeinfo = memory::safe_read<std::uintptr_t>(primary-8).value_or(0);
		if ( !typeinfo ) return;
		std::uintptr_t secondary{};
		for ( std::size_t offset = 16; offset < 0x600; offset += 8 ) {
			const auto candidate=primary+offset;
			if ( memory::safe_read<std::intptr_t>(candidate-16) != -0x20 || memory::safe_read<std::uintptr_t>(candidate-8) != typeinfo ) continue;
			if ( secondary ) return;
			secondary=candidate;
		}
		const auto event=secondary ? memory::safe_read<std::uintptr_t>(secondary+16).value_or(0) : 0;
		if ( !event || !code(event+8,"4c 8d 6f e0",4) || !code(event+0xe0,"e9 ? ? ? ?",5) ) return;
		bindings.store( std::make_shared<const killfeed_binding>( killfeed_binding{storage,find,primary,secondary,event,clear,lifetime_symbol,hidden_symbol} ), std::memory_order_release );
		if ( notice_hook->install_readonly( *client, secondary-client->base + 2 * sizeof(std::uintptr_t), event, reinterpret_cast<std::uintptr_t>( &death_event ) ) )
		{
			velocity::debug::log( "killfeed_runtime_ready" );
		}
	}
	void other::on_round_end( )
	{
		if ( killfeed_options.load( std::memory_order_acquire ) == 3 ) clear_pending.store( true, std::memory_order_release );
	}
	void other::clear_killfeed( )
	{
		clear_pending.store( true, std::memory_order_release );
	}
	void other::poll_killfeed( )
	{
		const auto flags = killfeed_options.load( std::memory_order_acquire );
		static bool preserving{ };
		static std::uint64_t identity{ };
		static float spawn_time{ };
		if ( preserving && !( flags & 1 ) ) clear_pending.store( true, std::memory_order_release );
		preserving = flags & 1;
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		const auto pawn = local && entities ? entities->by_handle( local->pawn_handle ) : std::nullopt;
		const auto spawn = systems::schemas::try_lookup( "C_CSPlayerPawnBase", fnv1a::runtime_hash( "m_flLastSpawnTimeIndex" ) );
		if ( pawn && spawn )
		{
			const auto time = memory::safe_read<float>( pawn->object + *spawn );
			if ( time && std::isfinite( *time ) && ( local->identity( ) != identity || *time != spawn_time ) )
			{
				identity = local->identity( );
				spawn_time = *time;
				if ( flags == 3 ) clear_pending.store( true, std::memory_order_release );
			}
		}
		if ( !clear_pending.load( std::memory_order_acquire ) ) return;
		const auto current = bindings.load( std::memory_order_acquire );
		const auto hud = current ? death_hud( *current ) : 0;
		if ( hud && memory::safe_read<std::uintptr_t>( hud + linux_event_data::death_children_offset ).value_or( 0 ) && clear_pending.exchange( false, std::memory_order_acq_rel ) )
		{
			reinterpret_cast<void ( * )( std::uintptr_t )>( current->clear )( hud );
		}
	}
} // namespace features::misc
