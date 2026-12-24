
// ================================================================================
// Find more on @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#include <utilities/debug_log.hpp>
#include <core/features/misc/viewmodel.hpp>
#include <core/features/misc/camera.hpp>
#include <core/systems/entities.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
namespace velocity::game {
	namespace {
		using calculate_fn = void ( * )( std::uintptr_t, math::vector3*, float* );
		std::atomic<calculate_fn> original{ };
		std::atomic<bool> enabled{ };
		std::atomic<unsigned> generation{ };
		std::atomic<float> x{ }, y{ }, z{ }, fov{ 68 };
		void calculate( std::uintptr_t player, math::vector3* offsets, float* output_fov )
		{
			const auto next = original.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}
			next( player, offsets, output_fov );
			const auto before = generation.load( std::memory_order_acquire );
			if ( before & 1 )
			{
				return;
			}
			const auto active = enabled.load( std::memory_order_relaxed );
			const math::vector3 wanted{ x.load( std::memory_order_relaxed ), y.load( std::memory_order_relaxed ),
										z.load( std::memory_order_relaxed ) };
			const auto wanted_fov = fov.load( std::memory_order_relaxed );
			if ( generation.load( std::memory_order_acquire ) != before )
			{
				return;
			}
			if ( active )
			{
				if ( offsets )
				{
					( void )memory::safe_write( reinterpret_cast<std::uintptr_t>( offsets ), wanted );
				}
				if ( output_fov )
				{
					( void )memory::safe_write( reinterpret_cast<std::uintptr_t>( output_fov ), wanted_fov );
				}
			}
			if (offsets) {
				const auto delta=duckpeek_viewmodel_delta(player);
				if (delta>0.f) {
					auto actual=memory::safe_read<math::vector3>(reinterpret_cast<std::uintptr_t>(offsets));
					if (actual && std::isfinite(actual->z)) {
						actual->z += delta;
						( void )memory::safe_write( reinterpret_cast<std::uintptr_t>( offsets ), *actual );
					}
				}
			}
		}
	} // namespace
	void update_viewmodel( )
	{
		const auto& cfg = settings::g_misc.m_viewmodel_adjust;
		bool active = cfg.enabled.value;
		math::vector3 wanted{ cfg.offset_x.value, cfg.offset_y.value, cfg.offset_z.value };
		float wanted_fov = cfg.fov.value;
		active = active && std::isfinite( wanted.x ) && std::isfinite( wanted.y ) && std::isfinite( wanted.z ) &&
				 std::isfinite( wanted_fov );
		// Only publish changes. The game can calculate its viewmodel on another
		// thread; republishing identical options on every present unnecessarily
		// makes that calculation fall back to native values during publication.
		if ( !active ) { wanted = {}; wanted_fov = 68.f; }
		static bool published{}, last_active{};
		static math::vector3 last_wanted{};
		static float last_fov{};
		if ( !published || active != last_active || wanted != last_wanted || wanted_fov != last_fov ) {
			generation.fetch_add( 1, std::memory_order_acq_rel );
			enabled.store( active, std::memory_order_relaxed );
			x.store( wanted.x, std::memory_order_relaxed );
			y.store( wanted.y, std::memory_order_relaxed );
			z.store( wanted.z, std::memory_order_relaxed );
			fov.store( wanted_fov, std::memory_order_relaxed );
			generation.fetch_add( 1, std::memory_order_release );
			last_active = active; last_wanted = wanted; last_fov = wanted_fov; published = true;
		}
		static auto* first = new hooking::relative_call;
		static auto* second = new hooking::relative_call;
		static bool ready = false;
		if ( ready )
		{
			return;
		}
		if ( !active && !settings::g_combat.m_duckpeek.enabled.value ) return;
		static auto retry = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry )
		{
			return;
		}
		retry = now + std::chrono::seconds( 1 );
		const auto module = memory::find_module( "libclient.so" );
		if ( !module ) return;
		const auto target = memory::resolve_in_module( *module, "55 48 89 e5 41 56 49 89 d6 41 55 49 89 fd 41 54 53 48 89 f3 e8 ? ? ? ?" );
		const auto outputs = memory::resolve_in_module( *module, "f3 41 0f 10 85 ? ? ? ? f3 0f 11 03 f3 41 0f 10 85 ? ? ? ? f3 0f 11 43 04 f3 41 0f 10 85 ? ? ? ? f3 0f 11 43 08 f3 41 0f 10 85 ? ? ? ?" );
		const auto block_a = memory::resolve_in_module( *module, "48 8d 55 bc c7 45 c8 00 00 00 00 48 8d 75 c0 e8 ? ? ? ?" );
		const auto block_b = memory::resolve_in_module( *module, "c7 45 a8 00 00 00 00 48 8d 75 a0 c7 45 9c 00 00 00 00 e8 ? ? ? ?" );
		if ( !target || !outputs || outputs < target || outputs - target > 0x400 || !block_a || !block_b ) return;
		const auto call_target = []( std::uintptr_t site ) {
			const auto op = memory::safe_read<std::uint8_t>( site );
			const auto displacement = memory::safe_read<std::int32_t>( site + 1 );
			return op == 0xe8 && displacement ? site + 5 + *displacement : std::uintptr_t{};
		};
		const auto site_a = block_a + 0xf, site_b = block_b + 0x12;
		if ( call_target(site_a) != target || call_target(site_b) != target ) return;
		original.store( reinterpret_cast<calculate_fn>( target ), std::memory_order_release );
		if ( !first->bound( ) && !first->bind( *module, site_a - module->base, target, reinterpret_cast<std::uintptr_t>( &calculate ) ) ) return;
		if ( !second->bound( ) && !second->bind( *module, site_b - module->base, target, reinterpret_cast<std::uintptr_t>( &calculate ) ) ) return;
		if ( !first->set_enabled( true ) || !second->set_enabled( true ) )
		{
			( void )first->restore( );
			( void )second->restore( );
			return;
		}
		ready = true;
		velocity::debug::log( "viewmodel_runtime_ready" );
		std::fprintf( stderr, "[velocity] native viewmodel offsets/FOV attached at two verified call sites\n" );
	}
} // namespace velocity::game
