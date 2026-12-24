
// ================================================================================
// Оригинал опубликован в @imguisource_bot
// TG: ImGui Source - @ImGui_Source_FIXNEY
// TG: shit src 🧨 - @il2cpp_src
// ================================================================================

#include <core/features/misc/removals.hpp>
#include <core/features/misc/flash_effect.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <core/systems/material_parameters.hpp>
#include <core/systems/convars.hpp>
#include <core/features/esp/visuals.hpp>
#include <utilities/hooking/instruction_byte.hpp>
#include <utilities/hooking/vtable.hpp>
#include <utilities/hooking/void_call_gate.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
namespace velocity::game {
	namespace {
		std::uintptr_t native_call_target( std::uintptr_t site )
		{
			const auto op = memory::safe_read<std::uint8_t>( site );
			const auto rel = memory::safe_read<std::int32_t>( site + 1 );
			return op == 0xe8 && rel ? site + 5 + *rel : 0;
		}
		std::atomic<bool> remove_smoke{ };
		using smoke_fn = void ( * )( std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t,
									 std::uintptr_t, std::uintptr_t );
		std::atomic<smoke_fn> smoke_original{ };
		void draw_smoke( std::uintptr_t a, std::uintptr_t b, std::uintptr_t c, std::uintptr_t d, std::uintptr_t e,
						 std::uintptr_t f, std::uintptr_t g )
		{
			auto disabled = remove_smoke.load( std::memory_order_relaxed );
						if ( !disabled )
			{
				if ( const auto next = smoke_original.load( std::memory_order_acquire ) )
				{
					next( a, b, c, d, e, f, g );
				}
			}
		}
		void update_decals( )
		{
			static auto* first = new hooking::void_call_gate;
			static auto* second = new hooking::void_call_gate;
			if ( !first->bound( ) || !second->bound( ) )
			{
				if ( !settings::g_misc.m_removals.decals.value ) return;
				static auto retry = std::chrono::steady_clock::time_point{ };
				const auto now = std::chrono::steady_clock::now( );
				if ( now < retry )
				{
					return;
				}
				retry = now + std::chrono::seconds( 1 );
				const auto module = memory::find_module( "libclient.so" );
				if ( !module ) return;
				const auto target = memory::resolve_in_module( *module, "55 49 89 f8 48 89 e5 41 57 41 56 41 55 41 89 cd 41 54 41 89 d4 53 41 83 f4 01 48 89 f3 48 81 ec 98 00 00 00" );
				const auto block_a = memory::resolve_in_module( *module, "48 8b bd 48 ff ff ff 31 c9 ba 01 00 00 00 48 89 de e8 ? ? ? ? e9 ? ? ? ?" );
				const auto block_b = memory::resolve_in_module( *module, "48 8b b5 ? f7 ff ff b9 01 00 00 00 31 d2 48 8b bd ? f7 ff ff e8 ? ? ? ? e9 ? ? ? ?" );
				if ( !target || !block_a || !block_b ) return;
				const auto site_a = block_a + 0x11, site_b = block_b + 0x15;
				if ( native_call_target( site_a ) != target || native_call_target( site_b ) != target ) return;
				if ( !first->bound( ) && !first->bind( *module, site_a - module->base, target ) ) return;
				if ( !second->bound( ) && !second->bind( *module, site_b - module->base, target ) ) return;
				std::fprintf( stderr, "[velocity] native decal opaque/translucent call gates bound\n" );
			}
			auto wanted = settings::g_misc.m_removals.decals.value;
			if ( !first->set_enabled( wanted ) || !second->set_enabled( wanted ) )
			{
				( void )first->restore( );
				( void )second->restore( );
				static bool reported = false;
				if ( !reported )
				{
					reported = true;
					std::fprintf( stderr,
								  "[velocity] native decal call gate ownership changed; restored owned calls\n" );
				}
			}
		}
		void update_legs( )
		{
			static auto* gate = new hooking::void_call_gate;
			if ( !gate->bound( ) )
			{
				if ( !settings::g_misc.m_removals.legs.value ) return;
				static auto retry = std::chrono::steady_clock::time_point{ };
				const auto now = std::chrono::steady_clock::now( );
				if ( now < retry )
				{
					return;
				}
				retry = now + std::chrono::seconds( 1 );
				const auto module = memory::find_module( "libclient.so" );
				if ( !module ) return;
				const auto target = memory::resolve_in_module( *module, "55 48 89 e5 41 57 41 56 49 89 fe 41 55 49 89 cd 41 54 49 89 f4 53 48 89 d3 48 81 ec 48 05 00 00" );
				const auto read = memory::resolve_in_module( *module, "48 8b 46 1c 4c 89 85 a8 fa ff ff 48 89 85 c8 fa ff ff 8b 46 24 89 85 d0 fa ff ff" );
				const auto block = memory::resolve_in_module( *module, "4c 8b 85 ? fa ff ff 48 8b 8d ? fa ff ff 48 8b 95 ? f9 ff ff 48 8b b5 ? f9 ff ff 48 8b bd ? f7 ff ff e8 ? ? ? ? e9 ? ? ? ?" );
				if ( !target || !read || read != target + 0x20 || !block ) return;
				const auto site = block + 0x23;
				if ( native_call_target( site ) != target || !gate->bind( *module, site - module->base, target ) ) return;
				std::fprintf( stderr, "[velocity] native firstperson legs call gate bound\n" );
			}
			auto wanted = settings::g_misc.m_removals.legs.value;
			if ( !gate->set_enabled( wanted ) )
			{
				( void )gate->restore( );
				static bool reported = false;
				if ( !reported )
				{
					reported = true;
					std::fprintf( stderr, "[velocity] native legs call gate ownership changed\n" );
				}
			}
		}
		using overhead_fn = bool ( * )( std::uintptr_t, std::uint32_t );
		std::atomic<overhead_fn> overhead_original{ };
		std::atomic<bool> overhead_enabled{ };
		std::atomic<std::uint64_t> overhead_identity{ };
		std::atomic<std::uintptr_t> overhead_pawn{ };
		bool is_owned_pawn( std::uintptr_t pawn, std::uint64_t key )
		{
			const auto entities = runtime_entities( );
			const auto local = latest_local_player( );
			const auto* layout = current_player_bindings( );
			if ( !entities || !local || !layout || !key || local->identity( ) != key ) return false;
			const auto owner = entities->by_handle( local->controller_handle ), record = entities->by_handle( local->pawn_handle );
			if ( !owner || !record || record->object != pawn || memory::safe_read<std::uintptr_t>( owner->object ) != layout->controller_vtable || memory::safe_read<std::uintptr_t>( pawn ) != layout->pawn_vtable || memory::safe_read<std::uint32_t>( owner->object + layout->pawn_handle ) != record->handle ) return false;
			const auto again = entities->by_handle( record->handle ),
					   owner_again = entities->by_handle( owner->handle );
			return again && owner_again && again->object == pawn && owner_again->object == owner->object &&
				   overhead_identity.load( std::memory_order_acquire ) == key;
		}
		bool draw_overhead( std::uintptr_t pawn, std::uint32_t slot )
		{
			const auto next = overhead_original.load( std::memory_order_acquire );
			if ( !next )
			{
				return false;
			}
			const auto wanted = overhead_enabled.load( std::memory_order_relaxed );
			if ( ( !wanted ) || pawn != overhead_pawn.load( std::memory_order_acquire ) )
			{
				const auto result = next( pawn, slot );
								return result;
			}
			const auto key = overhead_identity.load( std::memory_order_acquire );
			if ( !is_owned_pawn( pawn, key ) )
			{
				return next( pawn, slot );
			}
						return false;
		}
		void update_overhead( )
		{
			overhead_enabled.store( settings::g_misc.m_removals.overhead.value, std::memory_order_relaxed );
			const auto local = latest_local_player( );
			overhead_identity.store( local ? local->identity( ) : 0, std::memory_order_release );
			std::uintptr_t pawn = 0;
			if ( local && ( settings::g_misc.m_removals.overhead.value ) )
			{
				if ( const auto entities = runtime_entities( ) )
				{
					if ( const auto record = entities->by_handle( local->pawn_handle ) )
					{
						pawn = record->object;
					}
				}
			}
			overhead_pawn.store( pawn, std::memory_order_release );
			static auto* first = new hooking::relative_call;
			static auto* second = new hooking::relative_call;
			static bool ready = false;
			if ( ready )
			{
				return;
			}
			if ( !settings::g_misc.m_removals.overhead.value ) return;
			static auto retry = std::chrono::steady_clock::time_point{ };
			const auto now = std::chrono::steady_clock::now( );
			if ( now < retry )
			{
				return;
			}
			retry = now + std::chrono::seconds( 1 );
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return;
			const auto target = memory::resolve_in_module( *module, "55 48 89 e5 53 48 89 fb 48 83 ec 08 83 fe ff 75 15" );
			const auto body = memory::resolve_in_module( *module, "48 8b 93 a8 04 00 00 31 c0 48 85 d2 74 17 0f b6 42 58 84 c0 74 0f b8 01 00 00 00 89 f1 d3 e0 23 42 54 0f 95 c0 48 8b 5d f8 c9 c3" );
			const auto block_a = memory::resolve_in_module( *module, "83 ce ff 4c 89 ef e8 ? ? ? ? 84 c0 0f 84 30 06 00 00" );
			const auto block_b = memory::resolve_in_module( *module, "4c 8b 23 31 f6 4c 89 e7 e8 ? ? ? ? 84 c0 74 ba" );
			if ( !target || body != target + 0x26 || !block_a || !block_b ) return;
			const auto site_a = block_a + 6, site_b = block_b + 8;
			if ( native_call_target(site_a) != target || native_call_target(site_b) != target ) return;
			if ( !first->bound( ) && !first->bind( *module, site_a - module->base, target, reinterpret_cast<std::uintptr_t>( &draw_overhead ) ) ) return;
			if ( !second->bound( ) && !second->bind( *module, site_b - module->base, target, reinterpret_cast<std::uintptr_t>( &draw_overhead ) ) ) return;
			overhead_original.store( reinterpret_cast<overhead_fn>( target ), std::memory_order_release );
			if ( !first->set_enabled( true ) || !second->set_enabled( true ) )
			{
				( void )first->restore( );
				( void )second->restore( );
				return;
			}
			ready = true;
			std::fprintf( stderr, "[velocity] native overhead predicate attached at two verified callers\n" );
		}
		using material_float_fn = float ( * )( std::uintptr_t, const char*, float );
		std::atomic<material_float_fn> material_float_original{ };
		std::atomic<bool> skybox_fog_enabled{ };
		float get_material_float( std::uintptr_t material, const char* name, float fallback )
		{
			const auto next = material_float_original.load( std::memory_order_acquire );
			if ( !next )
			{
				return fallback;
			}
			const bool enabled = skybox_fog_enabled.load( std::memory_order_relaxed );
			const auto result = material_float_with_skybox_fog_option( next, material, name, fallback, enabled );
						return result;
		}
		void update_skybox_fog( )
		{
			skybox_fog_enabled.store( settings::g_misc.m_removals.skybox_fog.value, std::memory_order_relaxed );
			static auto* hook = new hooking::dispatch;
			if ( hook->active( ) )
			{
				return;
			}
			if ( !settings::g_misc.m_removals.skybox_fog.value ) return;
			static auto retry = std::chrono::steady_clock::time_point{ };
			const auto now = std::chrono::steady_clock::now( );
			if ( now < retry )
			{
				return;
			}
			retry = now + std::chrono::seconds( 1 );
			const auto module = memory::find_module( "libmaterialsystem2.so" );
			if ( !module ) return;
			const auto table = memory::find_vtable_by_rtti( module->base, "CMaterial2" );
			const auto target = memory::resolve_in_module( *module, "55 48 89 e5 41 57 66 41 0f 7e c7 41 56 41 55 41 54 53 48 83 ec 08 48 63 5f 18 4c 8b 77 20 48 c1 e3 06 4c 01 f3 49 39 de 74 4e" );
			const auto names = memory::resolve_in_module( *module, "49 8b 7e 28 4c 89 e6 48 85 ff 49 0f 44 fd e8 ? ? ? ? 85 c0 75 e0 f3 41 0f 10 06" );
			const auto result = memory::resolve_in_module( *module, "48 83 c4 08 66 41 0f 6e c7 5b 41 5c 41 5d 41 5e 41 5f 5d c3" );
			if ( !table || !target || names != target + 0x49 || result != target + 0x78 || memory::safe_read<std::uintptr_t>( table + linux_material_data::float_slot * 8 ) != target ) return;
			material_float_original.store( reinterpret_cast<material_float_fn>( target ), std::memory_order_release );
			if ( hook->install_readonly( *module, table - module->base + linux_material_data::float_slot * 8,
										 target, reinterpret_cast<std::uintptr_t>( &get_material_float ) ) )
			{
				std::fprintf(
					stderr, "[velocity] native material float getter attached at verified RELRO vtable slot\n" );
			}
			else if ( hook->active( ) )
			{
				( void )hook->reset( );
			}
		}
		using collect_reticle_fn = void ( * )( std::uintptr_t, std::uint8_t* );
		using should_draw_crosshair_fn = bool ( * )( std::uintptr_t );
		std::atomic<collect_reticle_fn> collect_reticle_original{ };
		std::atomic<should_draw_crosshair_fn> should_draw_crosshair_original{ };
		std::atomic<bool> crosshair_remove_enabled{ };
		std::atomic<bool> crosshair_force_enabled{ };
		void collect_reticle( std::uintptr_t reticle, std::uint8_t* out )
		{
			const auto next = collect_reticle_original.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}
			next( reticle, out );
			if ( out && crosshair_remove_enabled.load( std::memory_order_relaxed ) )
			{
				// Force HUD reticle show flag off natively without modifying the persisted "crosshair" ConVar.
				out[ 0 ] = 0;
			}
		}
		bool should_draw_crosshair( std::uintptr_t weapon )
		{
			const auto next = should_draw_crosshair_original.load( std::memory_order_acquire );
			const bool allow = next ? next( weapon ) : false;
			if ( crosshair_remove_enabled.load( std::memory_order_relaxed ) )
			{
				return false;
			}
			if ( allow )
			{
				return true;
			}
			return weapon != 0 && crosshair_force_enabled.load( std::memory_order_relaxed );
		}
		void update_crosshair( )
		{
			const bool want_remove = settings::g_misc.m_removals.crosshair.value;
			const bool want_force = settings::g_misc.m_hud.force_crosshair.value;
			crosshair_remove_enabled.store( want_remove, std::memory_order_relaxed );
			crosshair_force_enabled.store( want_force, std::memory_order_relaxed );

			static auto* collect_hook = new hooking::relative_call;
			static auto* should_draw_hook = new hooking::relative_call;
			if ( !collect_hook->bound( ) || !should_draw_hook->bound( ) )
			{
				if ( !want_remove && !want_force )
				{
					return;
				}
				static auto retry = std::chrono::steady_clock::time_point{ };
				const auto now = std::chrono::steady_clock::now( );
				if ( now < retry )
				{
					return;
				}
				retry = now + std::chrono::seconds( 1 );
				const auto module = memory::find_module( "libclient.so" );
				if ( !module )
				{
					return;
				}

				const auto collect_target = memory::resolve_in_module(
					*module,
					"55 48 89 e5 41 57 41 56 41 55 41 54 49 89 fc 53 48 83 ec 28 48 89 75 c8 e8 ? ? ? ? 49 89 c6 e8 ? ? ? ?" );
				const auto collect_block = memory::resolve_in_module(
					*module,
					"48 b8 00 00 00 00 ff ff ff ff 48 89 45 b0 b8 ff ff ff ff 66 0f ef c0 48 89 45 b8 0f 29 45 d0 48 c7 45 c0 00 00 00 00 48 c7 45 c8 ff ff ff ff 48 c7 45 e0 00 00 00 00 e8 ? ? ? ? 4c 89 e6 48 89 df e8 ? ? ? ?" );
				const auto should_draw_target = memory::resolve_in_module(
					*module,
					"55 48 89 e5 41 56 41 55 41 54 53 48 89 fb e8 ? ? ? ? 48 85 c0 74 ? 48 8d 05 ? ? ? ? 48 8b 40 08 44 0f b6 60 58 45 84 e4 75 ?" );
				const auto should_draw_block = memory::resolve_in_module(
					*module,
					"48 89 45 b0 e8 ? ? ? ? 48 8b 7d b0 84 c0 0f 84 ? ? ? ? 41 c6 84 24 ? ? ? ? 01 e8 ? ? ? ?" );
				if ( !collect_target || !collect_block || !should_draw_target || !should_draw_block )
				{
					return;
				}
				if ( should_draw_block <= collect_target || should_draw_block - collect_target > 0x700 )
				{
					return;
				}

				const auto collect_site = collect_block + 0x37;
				const auto should_draw_site = should_draw_block + 0x4;
				if ( native_call_target( collect_site ) != collect_target ||
					 native_call_target( should_draw_site ) != should_draw_target )
				{
					return;
				}

				if ( !collect_hook->bound( ) )
				{
					collect_reticle_original.store( reinterpret_cast<collect_reticle_fn>( collect_target ),
													std::memory_order_release );
					if ( !collect_hook->bind( *module, collect_site - module->base, collect_target,
											  reinterpret_cast<std::uintptr_t>( &collect_reticle ) ) )
					{
						return;
					}
				}
				if ( !should_draw_hook->bound( ) )
				{
					should_draw_crosshair_original.store(
						reinterpret_cast<should_draw_crosshair_fn>( should_draw_target ), std::memory_order_release );
					if ( !should_draw_hook->bind( *module, should_draw_site - module->base, should_draw_target,
												  reinterpret_cast<std::uintptr_t>( &should_draw_crosshair ) ) )
					{
						return;
					}
				}
				std::fprintf( stderr, "[velocity] native crosshair reticle/force hooks bound\n" );
			}

			if ( !collect_hook->set_enabled( want_remove ) )
			{
				( void )collect_hook->restore( );
			}
			if ( !should_draw_hook->set_enabled( want_force && !want_remove ) )
			{
				( void )should_draw_hook->restore( );
			}
		}
		void update_smoke( )
		{
			remove_smoke.store( settings::g_misc.m_removals.smoke.value, std::memory_order_relaxed );
			static auto* hook = new hooking::vtable;
			if ( hook->active( ) )
			{
				return;
			}
			if ( !settings::g_misc.m_removals.smoke.value ) return;
			static auto retry = std::chrono::steady_clock::time_point{ };
			const auto now = std::chrono::steady_clock::now( );
			if ( now < retry )
			{
				return;
			}
			retry = now + std::chrono::seconds( 1 );
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return;
			const auto table = memory::find_vtable_by_rtti( module->base, "CSmokeVolumeSceneObjectDesc" );
			const auto init = memory::resolve_in_module( *module, "48 8d 05 ? ? ? ? 48 89 df c7 05 ? ? ? ? 01 01 01 00 48 89 05 ? ? ? ?" );
			const auto draw = memory::resolve_in_module( *module, "55 48 89 e5 41 57 41 56 49 89 d6 41 55 4d 89 c5 41 54 49 89 f4 53 48 89 fb 48 83 ec 18 4c 8b 7d 10" );
			const auto tail = memory::resolve_in_module( *module, "4c 89 7d 10 48 83 c4 18 4d 89 e8 4c 89 f2 4c 89 e6 48 89 df 5b 41 5c 41 5d 41 5e 41 5f 5d e9 ? ? ? ?" );
			if ( !table || !init || !draw || !tail || tail < draw || tail - draw > 0x500 ) return;
			const auto relative = []( std::uintptr_t instruction ) {
				const auto displacement = memory::safe_read<std::int32_t>( instruction + 3 );
				return displacement ? instruction + 7 + *displacement : std::uintptr_t{};
			};
			const auto object = relative( init + 20 );
			if ( relative(init) != table || !object || !std::any_of( module->segments.begin(), module->segments.end(), [&]( const auto& seg ) { return seg.writable && object >= seg.begin && object <= seg.end && seg.end - object >= sizeof(std::uintptr_t); } ) || memory::safe_read<std::uintptr_t>(object) != table || memory::safe_read<std::uintptr_t>(table + 8) != draw ) return;
			unsigned getters{};
			for ( const auto site : memory::find_patterns( *module, "48 8d 05 ? ? ? ? c3" ) ) if ( relative(site) == object ) ++getters;
			if ( getters != 1 ) return;
			for ( unsigned i = 0; i < 24; ++i ) {
				const auto fn = memory::safe_read<std::uintptr_t>( table + i * 8 ).value_or( 0 );
				if ( !std::any_of( module->segments.begin(), module->segments.end(), [&]( const auto& seg ) { return seg.executable && fn >= seg.begin && fn < seg.end; } ) ) return;
			}
			smoke_original.store( reinterpret_cast<smoke_fn>( draw ), std::memory_order_release );
			if ( hook->attach( object, linux_visual_data::smoke_slots ) &&
				 hook->replace( linux_visual_data::smoke_draw_slot, reinterpret_cast<std::uintptr_t>( &draw_smoke ) ) )
			{
				std::fprintf( stderr, "[velocity] native smoke scene descriptor draw attached\n" );
			}
			else if ( hook->active( ) )
			{
				( void )hook->reset( );
			}
		}
	} // namespace

	void update_removals( )
	{
		update_flash_options( );
		update_smoke( );
		update_decals( );
		update_legs( );
		update_overhead( );
		update_skybox_fog( );
		update_crosshair( );

		apply_render_convar_removals( settings::g_misc.m_removals.skybox_3d.value );

		static auto* scope = new hooking::instruction_byte;
		static auto next = std::chrono::steady_clock::time_point{ };
		if ( !scope->bound( ) )
		{
			if ( !settings::g_misc.m_removals.scope.value ) return;
			const auto now = std::chrono::steady_clock::now( );
			if ( now < next )
			{
				return;
			}
			next = now + std::chrono::seconds( 1 );
			auto module = memory::find_module( "libclient.so" );
			if ( !module ) return;
			const auto caller = memory::resolve_in_module( *module, "48 85 c0 74 0f 48 8b b5 ? f7 ff ff 48 89 c7 e8 ? ? ? ? 0f b6 85 ? f8 ff ff e9 ? ? ? ?" );
			if ( !caller ) return;
			const auto function = native_call_target( caller + 15 );
			const auto visible = memory::find_patterns( *module, "41 c6 44 24 04 01" );
			const auto invisible = memory::find_patterns( *module, "41 c6 44 24 04 00" );
			std::uintptr_t instruction{};
			for ( const auto a : visible ) for ( const auto b : invisible ) if ( b == a + 0x23e && a >= 0xce && a - 0xce == function ) {
				if ( instruction ) return;
				instruction = a;
			}
			if ( !instruction || !scope->bind( *module, instruction - module->base,
							   linux_visual_data::scope_visible_instruction, 5, 0 ) )
			{
				return;
			}
			std::fprintf( stderr,
						  "[velocity] native scope removal bound to verified render parameter immediate\n" );
		}
		const auto wanted = settings::g_misc.m_removals.scope.value;
		if ( !scope->set_enabled( wanted ) )
		{
			static bool warned = false;
			if ( !warned )
			{
				warned = true;
				std::fprintf( stderr,
							  "[velocity] native scope removal could not update its owned instruction\n" );
			}
			return;
		}
	}
} // namespace velocity::game
