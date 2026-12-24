
// ================================================================================
// Community links:
// - @imguisource_bot
// - @ImGui_Source_FIXNEY (ImGui Source)
// - @il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/round_context.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/fnv1a.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <dlfcn.h>
#include <memory>

namespace velocity::game {
	namespace {
		std::atomic<bool> ready{};
		round_context_binding binding;
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool writable = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && ( !writable || segment.writable ) && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		struct accessor { std::uintptr_t address{}, storage{}; std::uint32_t offset{}; };
		std::vector<accessor> accessors( const memory::module& module, bool floating )
		{
			const auto pattern = floating ? "48 8d 05 ? ? ? ? 48 8b 00 f3 0f 10 40 ? c3" : "48 8d 05 ? ? ? ? 48 8b 00 8b 40 ? c3";
			std::vector<accessor> result;
			for ( const auto address : memory::find_patterns( module, pattern ) )
			{
				std::array<std::byte, 16> code;
				const auto size = floating ? 16u : 14u;
				if ( !memory::copy_read( address, code.data( ), size ) ) continue;
				const auto storage = memory::resolve_in_bytes( std::span( code ).first( 7 ), "48 8d 05 * ? ? ? ?", address );
				const auto offset = std::to_integer<std::uint32_t>( code[ size - 2 ] );
				if ( storage % 8 || !contains( module, storage, 8, true ) || offset < 8 || offset >= 128 || offset % 4 ) continue;
				result.push_back( { address, storage, offset } );
			}
			return result;
		}
	}
	std::optional<round_context_binding> discover_round_clock( const memory::module& module )
	{
		const auto floats = accessors( module, true ), integers = accessors( module, false );
		std::optional<round_context_binding> result;
		for ( const auto& time : floats ) for ( const auto& tick : integers )
		{
			// An adjacent float/tick accessor pair, corroborated by independent copies.
			// Field displacements come from the instructions; no global-vars layout is assumed.
			if ( time.storage != tick.storage || tick.address <= time.address || tick.address - time.address > 64 || tick.offset <= time.offset ) continue;
			const auto copies = []( const auto& list, const auto& selected ) { return std::count_if( list.begin( ), list.end( ), [ & ]( const auto& item ) { return item.storage == selected.storage && item.offset == selected.offset; } ); };
			if ( copies( floats, time ) < 2 || copies( integers, tick ) < 2 ) continue;
			if ( result && ( result->clock_storage != time.storage || result->clock_offset != time.offset || result->tick_offset != tick.offset ) ) return {};
			result = round_context_binding{ time.storage, time.offset, tick.offset, {} };
		}
		return result;
	}
	std::optional<round_context_binding> discover_round_context( const memory::module& module )
	{
		auto result = discover_round_clock( module );
		if ( !result ) return {};
		auto& layout = result->rules;
		layout.proxy_vtable = memory::find_vtable_by_rtti( module.base, "C_CSGameRulesProxy" );
		layout.rules_vtable = memory::find_vtable_by_rtti( module.base, "C_CSGameRules" );
		const auto proxy = systems::discover_schema_class( module, "C_CSGameRulesProxy" ), rules = systems::discover_schema_class( module, "C_CSGameRules" );
		if ( !layout.proxy_vtable || !layout.rules_vtable || !proxy || !rules ) return {};
		const auto field = []( const auto& owner, const char* name, unsigned width ) -> std::optional<std::uint32_t> {
			const auto found = owner.fields.find( fnv1a::runtime_hash( name ) );
			return owner.size >= width && found != owner.fields.end( ) && found->second <= owner.size - width ? std::optional{ found->second } : std::nullopt;
		};
		const auto pointer = field( *proxy, "m_pGameRules", 8 ), phase = field( *rules, "m_gamePhase", 4 ), intro = field( *rules, "m_bTeamIntroPeriod", 1 ), freeze = field( *rules, "m_bFreezePeriod", 1 ), start = field( *rules, "m_fRoundStartTime", 4 );
		if ( !pointer || !phase || !intro || !freeze || !start ) return {};
		layout.pointer = *pointer; layout.phase = *phase; layout.intro = *intro; layout.freeze = *freeze; layout.round_start = *start;
		return result;
	}
	void poll_round_context( )
	{
		if ( ready.load( std::memory_order_acquire ) ) return;
		static std::uintptr_t rejected_base{};
		static std::string rejected_build;
		const auto module = memory::find_module( "libclient.so" );
		if ( !module || ( rejected_base == module->base && rejected_build == module->build_id ) ) return;
		std::unique_ptr<void, int ( * )( void* )> hold( dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ), &dlclose );
		if ( !hold ) return;
		const auto retained = memory::find_module( module->path );
		if ( !retained || retained->base != module->base || retained->build_id != module->build_id ) return;
		const auto found = discover_round_context( *retained );
		if ( !found )
		{
			rejected_base = module->base; rejected_build = module->build_id;
			std::fprintf( stderr, "[velocity] native round context discovery rejected: clock/schema/RTTI missing or ambiguous\n" );
			return;
		}
		binding = *found;
		// Retain the successful module reference for published readers.
		( void )hold.release( );
		ready.store( true, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native round context bound: clock=%zx time=%x tick=%x proxy=%x phase=%x intro=%x freeze=%x start=%x\n", binding.clock_storage - module->base, binding.clock_offset, binding.tick_offset, binding.rules.pointer, binding.rules.phase, binding.rules.intro, binding.rules.freeze, binding.rules.round_start );
	}
	std::optional<float> current_round_time( )
	{
		return ready.load( std::memory_order_acquire ) ? read_current_time( binding.clock_storage, binding.clock_offset ) : std::nullopt;
	}
	std::uintptr_t current_global_vars( )
	{
		return ready.load( std::memory_order_acquire ) ? memory::safe_read<std::uintptr_t>(binding.clock_storage).value_or(0) : 0;
	}
	std::optional<rules_frame> current_round_rules( const entity_view& entities )
	{
		if ( !ready.load( std::memory_order_acquire ) || !entities.valid( ) ) return {};
		thread_local std::uint32_t handle = 0xffffffff;
		thread_local auto next_scan = std::chrono::steady_clock::time_point{};
		auto proxy = entities.by_handle( handle );
		if ( !proxy || memory::safe_read<std::uintptr_t>( proxy->object ) != binding.rules.proxy_vtable )
		{
			proxy.reset( ); handle = 0xffffffff;
			const auto now = std::chrono::steady_clock::now( );
			if ( now < next_scan ) return {};
			next_scan = now + std::chrono::milliseconds( 500 );
			for ( const auto& entity : entities.records( ) )
				if ( memory::safe_read<std::uintptr_t>( entity.object ) == binding.rules.proxy_vtable ) { proxy = entity; handle = entity.handle; break; }
		}
		const auto result = proxy ? read_game_rules( entities, *proxy, binding.rules ) : std::nullopt;
		return result;
	}
}
