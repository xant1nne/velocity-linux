
// ================================================================================
// +------------------------------------------------+
// | TG Bot: @imguisource_bot                       |
// | ImGui Source: @ImGui_Source_FIXNEY                        |
// | shit src 🧨: @il2cpp_src                        |
// +------------------------------------------------+
// ================================================================================

#include <core/features/misc/dlight.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/debug_log.hpp>
#include <algorithm>
#include <span>
#include <core/systems/schemas.hpp>
#include <utilities/addresses/dlight_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/memory/memory.hpp>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <chrono>
namespace features::misc {
	namespace {
		constexpr std::uint32_t light_key = 0x564c4954;
		std::atomic<unsigned> revision{};
		std::atomic<std::uint64_t> color_radius{};
		std::atomic<std::uint32_t> z_offset{};
		std::atomic<bool> enabled{};
		struct light_binding { std::uintptr_t storage{}, manager{}, table{}, allocate{}, clock{}; };
		std::optional<light_binding> discover_light()
		{
			const auto module=memory::find_module("libclient.so"); if(!module) return {};
			const auto table=memory::find_vtable_by_rtti(module->base,"CDynamicLightManager");
			const auto loop=memory::resolve_in_module(*module,"44 3b 6c 13 3c 0f 84 85 01 00 00 83 c0 01 48 83 c2 50 83 f8 20");
			const auto store=memory::resolve_in_module(*module,"44 89 68 3c 89 48 44");
			const auto tail=memory::resolve_in_module(*module,"48 8b 72 60 48 89 55 b8 48 85 f6");
			if(!table || !loop || !store || !tail || loop < module->base+0x60) return {};
			const auto allocate=loop-0x60;
			const auto executable=[&](std::uintptr_t addr,std::size_t n){return std::any_of(module->segments.begin(),module->segments.end(),[&](const auto& seg){return seg.executable && addr>=seg.begin && addr<=seg.end && n<=seg.end-addr;});};
			const auto code=[&](std::uintptr_t addr,const char* pattern,std::size_t n){return executable(addr,n) && memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(addr),n),pattern,addr)==addr;};
			if(!code(allocate,"55 48 8d 87 18 1e 00 00 48 89 e5 41 57 41 56 41 55 41 89 f5",20) || store != allocate+0x127 || tail != allocate+0xce) return {};
			std::uintptr_t clock{}; unsigned calls{};
			for(const auto site:memory::find_patterns(*module,"41 8b 7f 2c e8 ? ? ? ? f3 41 0f 10 57 18")) {
				const auto d=memory::safe_read<std::int32_t>(site+5); if(!d) return {};
				const auto candidate=site+9+*d;
				if(!code(candidate,"85 ff 75 1c 48 8d 05 ? ? ? ?",11) || (clock && clock!=candidate)) return {};
				clock=candidate; ++calls;
			}
			if(!clock || calls<1) return {};
			std::optional<light_binding> result;
			for(const auto site:memory::find_patterns(*module,"48 8d 0d ? ? ? ? 48 89 0d ? ? ? ?")) {
				const auto a=memory::safe_read<std::int32_t>(site+3),b=memory::safe_read<std::int32_t>(site+10); if(!a||!b) continue;
				const auto storage=site+7+*a,registry=site+14+*b;
				if(storage!=registry+8 || !std::any_of(module->segments.begin(),module->segments.end(),[&](const auto& seg){return seg.writable && registry>=seg.begin && registry<=seg.end && seg.end-registry>=16;})) continue;
				const auto manager=memory::safe_read<std::uintptr_t>(storage).value_or(0);
				if(memory::safe_read<std::uintptr_t>(registry)!=storage || !manager || memory::safe_read<std::uintptr_t>(manager)!=table) continue;
				if(result && result->manager!=manager) return {};
				result=light_binding{storage,manager,table,allocate,clock};
			}
			return result;
		}
		bool entry_owned( std::uintptr_t manager, std::uintptr_t entry )
		{
			const auto first = manager + linux_dlight_data::entries_offset;
			return entry >= first && ( entry - first ) % linux_dlight_data::entry_stride == 0 && ( entry - first ) / linux_dlight_data::entry_stride < linux_dlight_data::entry_count && memory::safe_read<std::uint32_t>( entry + linux_dlight_data::key_offset ) == light_key;
		}
	}
	void update_dlight( const dlight_options& requested )
	{
		auto options = requested;
		revision.fetch_add( 1, std::memory_order_acq_rel );
		color_radius.store( ( std::uint64_t( std::bit_cast<std::uint32_t>( options.radius ) ) << 32 ) | options.color, std::memory_order_relaxed );
		z_offset.store( std::bit_cast<std::uint32_t>( options.z_offset ), std::memory_order_relaxed );
		enabled.store( valid_dlight( options ), std::memory_order_relaxed );
		revision.fetch_add( 1, std::memory_order_release );
	}
	void poll_dlight( )
	{
		const auto generation = revision.load( std::memory_order_acquire );
		if ( generation & 1 ) return;
		const auto bits = color_radius.load( std::memory_order_relaxed );
		const dlight_options options{ enabled.load( std::memory_order_relaxed ), std::uint32_t( bits ), std::bit_cast<float>( std::uint32_t( bits >> 32 ) ), std::bit_cast<float>( z_offset.load( std::memory_order_relaxed ) ) };
		std::atomic_thread_fence( std::memory_order_acquire );
		if ( revision.load( std::memory_order_acquire ) != generation ) return;
		static std::optional<light_binding> binding;
		static auto retry = std::chrono::steady_clock::time_point{};
		if ( !binding && !options.enabled ) return;
		if(!binding) {
			const auto now=std::chrono::steady_clock::now(); if(now<retry) return; retry=now+std::chrono::seconds(1);
			binding=discover_light(); if(!binding) return;
			velocity::debug::log("dlight_runtime_ready");
		}
		const auto manager = memory::safe_read<std::uintptr_t>( binding->storage ).value_or( 0 );
		if ( !manager || memory::safe_read<std::uintptr_t>( manager ) != binding->table ) return;
		static std::uintptr_t owned_manager{}, entry{};
		if ( owned_manager != manager ) { owned_manager = manager; entry = 0; }
		const auto allocate = reinterpret_cast<std::uintptr_t ( * )( std::uintptr_t, std::uint32_t, int )>( binding->allocate );
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		const auto* player = velocity::game::current_player_bindings( );
		const auto pawn = local && entities ? entities->by_handle( local->pawn_handle ) : std::nullopt;
		const bool ready = valid_dlight( options ) && local && local->alive( ) && local->current_time && pawn && player && memory::safe_read<std::uintptr_t>( pawn->object ) == player->pawn_vtable;
		if ( !ready )
		{
			if ( entry && entry_owned( manager, entry ) ) ( void )allocate( manager, light_key, 0 );
			entry = 0;
			return;
		}
		const auto node = memory::safe_read<std::uintptr_t>( pawn->object + player->scene ).value_or( 0 );
		auto origin = node ? memory::safe_read<math::vector3>( node + player->origin ) : std::nullopt;
		if ( !origin || !std::isfinite( origin->x ) || !std::isfinite( origin->y ) || !std::isfinite( origin->z ) ) return;
		origin->z += options.z_offset;
		const auto now = reinterpret_cast<float ( * )( int )>( binding->clock )( 0 );
		if ( !std::isfinite( now ) || now < 0 ) return;
		if ( !entry || !entry_owned( manager, entry ) ) entry = allocate( manager, light_key, 0 );
		if ( !entry_owned( manager, entry ) ) { entry = 0; return; }
		const auto color = ( options.color & 0xffffffu ) | ( 5u << 24 );
		const bool written = memory::safe_write( entry + 0x04, *origin ) && memory::safe_write( entry + 0x10, options.radius ) && memory::safe_write( entry + 0x14, color ) && memory::safe_write( entry + 0x18, now + 5.f ) && memory::safe_write<float>( entry + 0x1c, 0.f );
		if ( !written ) { ( void )allocate( manager, light_key, 0 ); entry = 0; return; }
	}
}
