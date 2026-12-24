
// ================================================================================
// Telegram:
// - Bot: https://t.me/imguisource_bot
// - ImGui Source: https://t.me/ImGui_Source_FIXNEY
// - shit src 🧨: https://t.me/il2cpp_src
// ================================================================================

#include <utilities/debug_log.hpp>
#include <core/features/esp/glow.hpp>
#include <core/features/esp/item/item.chams.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/fnv1a.hpp>
#include <memory>
#include <utilities/addresses/glow_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <fstream>
namespace features::esp {
	namespace {
		std::array<std::atomic<std::uint64_t>, 12> styles;
		std::atomic<unsigned> revision{};
		std::atomic<std::uint32_t> viewer{};
		std::atomic<int> view_team{};
		std::atomic<bool> team_mode{ true }, thirdperson{}, attached{};
		std::array<hooking::relative_call*, 2> hooks{ new hooking::relative_call, new hooking::relative_call };
		struct glow_binding { std::uintptr_t property_table{}, predicate{}, color{}, notify{}; std::uint32_t property_offset{}; memory::module client; };
		std::atomic<std::shared_ptr<const glow_binding>> binding;
		using identities = std::unordered_map<std::uintptr_t, velocity::game::entity_record>;
		std::atomic<std::shared_ptr<const identities>> tracked;
		std::optional<glow_style> style_for( const velocity::game::entity_record& entity )
		{
			const auto generation = revision.load( std::memory_order_acquire );
			if ( generation & 1 || !viewer.load( std::memory_order_relaxed ) ) return {};
			const auto current = binding.load( std::memory_order_acquire );
			const auto* player = velocity::game::current_player_bindings( );
			const auto table = memory::safe_read<std::uintptr_t>( entity.object );
			if ( !current || !player || !table ) return {};
			int target = -1;
			if ( *table == player->pawn_vtable )
			{
				const auto team = memory::safe_read<std::uint8_t>( entity.object + player->team );
				const auto health = memory::safe_read<int>( entity.object + player->health );
				if ( !team || !health ) return {};
				target = player_glow_target( entity.handle == viewer.load( std::memory_order_relaxed ), !team_mode.load( std::memory_order_relaxed ) || *team != view_team.load( std::memory_order_relaxed ), *health <= 0, thirdperson.load( std::memory_order_relaxed ) );
			}
			else if ( std::any_of( styles.begin( ) + 6, styles.end( ), []( const auto& style ) { return ( style.load( std::memory_order_relaxed ) & 1u ) != 0; } ) )
				if ( const auto group = item::runtime_dropped_chams_group( entity.object, current->client ) ) target = 6 + int( *group );
			if ( target < 0 ) return {};
			const auto word = styles[ target ].load( std::memory_order_relaxed );
			std::atomic_thread_fence( std::memory_order_acquire );
			if ( revision.load( std::memory_order_acquire ) != generation || !( word & 1 ) ) return {};
			return glow_style{ true, std::uint32_t( word >> 1 ) };
		}
		std::optional<glow_style> property_style( std::uintptr_t property )
		{
			if ( !attached.load( std::memory_order_acquire ) || !property ) return {};
			const auto current = binding.load( std::memory_order_acquire );
			const auto known = tracked.load( std::memory_order_acquire );
			if ( !current || !known || memory::safe_read<std::uintptr_t>( property ) != current->property_table ) return {};
			const auto owner = memory::safe_read<std::uintptr_t>( property + 0x18 ).value_or( 0 );
			if ( !owner || property != owner + current->property_offset ) return {};
			const auto found = known->find( owner );
			const auto entities = velocity::game::runtime_entities( );
			const auto entity = found != known->end( ) && entities ? entities->by_handle( found->second.handle ) : std::nullopt;
			if ( !entity || entity->object != owner || entity->identity != found->second.identity ) return {};
			return style_for( *entity );
		}
		bool is_glowing( std::uintptr_t property )
		{
			if ( property_style( property ) )
			{
				return true;
			}
			const auto current = binding.load( std::memory_order_acquire );
			return current ? reinterpret_cast<bool ( * )( std::uintptr_t )>( current->predicate )( property ) : false;
		}
		void glow_color( std::uintptr_t property, float* color )
		{
			if ( const auto style = property_style( property ); style && color )
			{
				for ( unsigned i = 0; i < 4; ++i ) color[ i ] = float( ( style->color >> ( i * 8 ) ) & 255 ) / 255.f;

				return;
			}
			if ( const auto current = binding.load( std::memory_order_acquire ) ) reinterpret_cast<void ( * )( std::uintptr_t, float* )>( current->color )( property, color );
		}
	}
	void update_glow( const glow_options& requested )
	{
		auto options = requested;
		static glow_options previous;
		if ( options == previous ) return;
		revision.fetch_add( 1, std::memory_order_acq_rel );
		for ( unsigned i = 0; i < styles.size( ); ++i ) styles[ i ].store( ( std::uint64_t( options.targets[ i ].color ) << 1 ) | options.targets[ i ].enabled, std::memory_order_relaxed );
		viewer.store( options.pawn, std::memory_order_relaxed );
		view_team.store( options.team, std::memory_order_relaxed );
		team_mode.store( options.team_mode, std::memory_order_relaxed );
		thirdperson.store( options.thirdperson, std::memory_order_relaxed );
		revision.fetch_add( 1, std::memory_order_release );
		previous = options;
	}
	void poll_glow( )
	{
		using state = std::pair<std::uintptr_t, std::uint32_t>;
		static std::unordered_map<std::uint32_t, state> previous;
		const bool any_enabled = std::any_of( styles.begin( ), styles.end( ), []( const auto& style ) {
			return ( style.load( std::memory_order_relaxed ) & 1u ) != 0;
		} );
		if ( !any_enabled && previous.empty( ) )
		{
			return;
		}
		if ( !attached.load( std::memory_order_acquire ) )
		{
			static auto retry = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now();
			if ( now < retry ) return;
			retry = now + std::chrono::seconds(1);
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return;
			const auto offset = systems::schemas::try_lookup( "C_BaseModelEntity", fnv1a::runtime_hash( "m_Glow" ) );
			const auto glowing = systems::schemas::try_lookup( "CGlowProperty", fnv1a::runtime_hash( "m_bGlowing" ) );
			const auto color_offset = systems::schemas::try_lookup( "CGlowProperty", fnv1a::runtime_hash( "m_glowColorOverride" ) );
			const auto table = memory::find_vtable_by_rtti( module->base, "C_BaseModelEntity::NetworkVar_m_Glow" );
			const auto predicate = memory::resolve_in_module( *module, "0f b6 47 51 c3" );
			const auto color = memory::resolve_in_module( *module, "55 48 89 f8 48 89 e5 53 48 89 f3 48 83 ec 08 81 7f 40 00 00 00 ff" );
			const auto model = memory::resolve_in_module( *module, "4c 8d af 68 0d 00 00" );
			const auto block = memory::resolve_in_module( *module, "48 83 ec 30 e8 ? ? ? ? 4d 85 e4 0f 84 ? ? ? ? 84 c0 0f 84 ? ? ? ? 48 8b 7b 18 48 85 ff" );
			const auto color_site = memory::resolve_in_module( *module, "e8 ? ? ? ? 48 89 df 44 8b 73 30 f3 41 0f 10" );
			if ( !offset || *offset != 0xd68 || !glowing || *glowing != 0x51 || !color_offset || *color_offset != 0x40 || !table || !predicate || !color || !model || !block || !color_site ) return;
			const auto call_target = []( std::uintptr_t site ) {
				const auto op = memory::safe_read<std::uint8_t>(site);
				const auto rel = memory::safe_read<std::int32_t>(site+1);
				return op == 0xe8 && rel ? site + 5 + *rel : std::uintptr_t{};
			};
			const auto predicate_site = block + 4;
			if ( call_target(predicate_site) != predicate || call_target(color_site) != color || color_site < block || color_site - block > 0x200 ) return;
			std::uintptr_t notify{};
			for ( const auto site : memory::find_patterns( *module, "48 89 df e8 ? ? ? ? 48 8b 7b 08 e8 ? ? ? ? 48 8b 7b 08 48 8b 5d f8" ) ) {
				const auto candidate = call_target( site + 12 );
				if ( !candidate || !std::any_of( module->segments.begin(), module->segments.end(), [&]( const auto& seg ) { return seg.executable && candidate >= seg.begin && candidate <= seg.end && seg.end - candidate >= 14; } ) ) return;
				const auto matches = memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( candidate ), std::size_t{14} ), "48 8b bf a8 04 00 00 48 85 ff 74 0c e9 ?", candidate );
				if ( matches != candidate || ( notify && notify != candidate ) ) return;
				notify = candidate;
			}
			if ( !notify ) return;
			binding.store( std::make_shared<const glow_binding>( glow_binding{table,predicate,color,notify,*offset,*module} ), std::memory_order_release );
			if ( !hooks[0]->bound() && !hooks[0]->bind( *module, predicate_site-module->base, predicate, reinterpret_cast<std::uintptr_t>( &is_glowing ) ) ) return;
			if ( !hooks[1]->bound() && !hooks[1]->bind( *module, color_site-module->base, color, reinterpret_cast<std::uintptr_t>( &glow_color ) ) ) return;
			if ( !hooks[0]->set_enabled(true) || !hooks[1]->set_enabled(true) ) return;
			attached.store( true, std::memory_order_release );
			velocity::debug::log( "glow_runtime_ready" );
			std::fprintf( stderr, "[velocity] native runtime glow attached\n" );
		}
		static auto next = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now( );
		if ( now < next ) return;
		next = now + std::chrono::milliseconds( 100 );
		const auto entities = velocity::game::runtime_entities( );
		const auto current_binding = binding.load( std::memory_order_acquire );
		if ( !entities || !current_binding ) return;
		std::unordered_map<std::uint32_t, state> current;
		auto next_tracked = std::make_shared<identities>();
		for ( const auto& entity : entities->records( ) )
		{
			const auto style = style_for( entity );
			const auto old = previous.find( entity.handle );
			if ( !style && old == previous.end( ) ) continue;
			if ( style ) { current.emplace( entity.handle, state{ entity.object, style->color } ); next_tracked->emplace( entity.object, entity ); }
			if ( style && old != previous.end( ) && old->second == state{ entity.object, style->color } ) continue;
			if ( memory::safe_read<std::uintptr_t>( entity.object + current_binding->property_offset ) != current_binding->property_table ) continue;
			reinterpret_cast<void ( * )( std::uintptr_t )>( current_binding->notify )( entity.object );
		}
		tracked.store( std::move( next_tracked ), std::memory_order_release );
		previous = std::move( current );
	}
}
