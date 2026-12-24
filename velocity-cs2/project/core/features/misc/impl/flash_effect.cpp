
// ================================================================================
// -----------------[ TELEGRAM SOURCE ]-----------------
// * BOT:     t.me/imguisource_bot
// * CHANNEL: t.me/ImGui_Source_FIXNEY (ImGui Source)
// * CH 2:    t.me/il2cpp_src (shit src 🧨)
// -----------------------------------------------------
// ================================================================================

#include <utilities/debug_log.hpp>
#include <core/systems/schemas.hpp>
#include <core/features/misc/flash_effect.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/fnv1a.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
namespace velocity::game {
	namespace {
		std::uint32_t max_alpha{};
		using build_fn = void ( * )( std::uintptr_t, int, std::uintptr_t, std::uintptr_t, flash_render_view );
		std::atomic<build_fn> original{ };
		std::atomic<float> configured_alpha{ 100 };
		std::atomic<std::uint64_t> context{ };
		template <class T> std::optional<T> field( std::uintptr_t object, std::uint32_t offset )
		{
			return object ? memory::safe_read<T>( object + offset ) : std::nullopt;
		}
		struct view_state {
			entity_record pawn;
			float maximum{ };
		};
		std::optional<view_state> flash_view( std::uint64_t key )
		{
			const auto entities = runtime_entities( );
			const auto local = latest_local_player( );
			const auto* player = current_player_bindings( );
			if ( !entities || !local || !player || !key || local->controller_handle != std::uint32_t( key >> 32 ) || local->view_pawn( ) != std::uint32_t( key ) ) return {};
			const auto owner = entities->by_handle( local->controller_handle );
			const auto pawn = entities->by_handle( local->view_pawn( ) );
			if ( !owner || !pawn || memory::safe_read<std::uintptr_t>( owner->object ) != player->controller_vtable || memory::safe_read<std::uintptr_t>( pawn->object ) != player->pawn_vtable ) return {};
			const auto m = field<float>( pawn->object, max_alpha );
			if ( !m || !std::isfinite( *m ) || *m < 0 || *m > 255.01f )
			{
				return { };
			}
			view_state result{ *pawn, *m };
						const auto again = entities->by_handle( pawn->handle ), owner_now = entities->by_handle( owner->handle );
			if ( !again || !owner_now || again->object != pawn->object || owner_now->object != owner->object ||
				 context.load( std::memory_order_acquire ) != key )
			{
				return { };
			}
			return result;
		}
		void build_flash( std::uintptr_t a, int index, std::uintptr_t graph, std::uintptr_t image,
						  flash_render_view frame )
		{
			const auto next = original.load( std::memory_order_acquire );
			if ( !next )
			{
				return;
			}
			auto percent = configured_alpha.load( std::memory_order_relaxed );
			if ( percent == 0 )
			{
				return;
			}
			if ( percent >= 100 )
			{
				next( a, index, graph, image, frame );
				return;
			}
			const auto key = context.load( std::memory_order_acquire );
			const auto view = flash_view( key );

			if ( percent > 0 && percent < 100 && view && context.load( std::memory_order_acquire ) == key )
			{
				const float maximum = percent / 100.f * 255.f;
				if ( view->maximum != maximum )
				{
					( void )memory::safe_write( view->pawn.object + max_alpha, maximum );
				}
			}
						if ( percent != 0 )
			{
				next( a, index, graph, image, frame );
			}
		}
	} // namespace
	void update_flash_options( )
	{
		const auto value = settings::g_misc.m_removals.flash_alpha.value;
		configured_alpha.store( std::isfinite( value ) ? std::clamp( value, 0.f, 100.f ) : 100.f,
								std::memory_order_relaxed );
		const auto local = latest_local_player( );
		context.store( local ? ( std::uint64_t( local->controller_handle ) << 32 ) | local->view_pawn( ) : 0,
					   std::memory_order_release );
		static auto* first = new hooking::relative_call;
		static auto* second = new hooking::relative_call;
		static bool ready = false;
		if ( ready )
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
		if ( !module ) return;
		const auto field = []( const char* name ) { return systems::schemas::try_lookup( "C_CSPlayerPawnBase", fnv1a::runtime_hash( name ) ); };
		const auto maximum = field( "m_flFlashMaxAlpha" );
		if ( !maximum ) return;
		const auto target = memory::resolve_in_module( *module, "55 48 89 e5 41 57 41 56 41 55 41 54 53 48 81 ec b8 01 00 00 48 89 bd 38 fe ff ff 85 f6 0f 88 b5 00 00 00" );
		const auto block_a = memory::resolve_in_module( *module, "66 0f 6f 45 c0 48 89 45 d4 0f 11 04 24 f3 0f 6f 45 cc 0f 11 44 24 0c e8 ? ? ? ? 48 83 c4 20" );
		const auto block_b = memory::resolve_in_module( *module, "48 8b 85 ? ? ? ? 0f 11 04 24 f3 0f 6f 85 ? ? ? ? 0f 11 44 24 0c 48 8b 8d ? ? ? ? 48 8b 95 ? ? ? ? 48 8d b8 98 13 00 00 e8 ? ? ? ? 48 83 c4 20" );
		if ( !target || !block_a || !block_b ) return;
		const auto call_target = []( std::uintptr_t site ) {
			const auto op = memory::safe_read<std::uint8_t>( site );
			const auto displacement = memory::safe_read<std::int32_t>( site + 1 );
			return op == 0xe8 && displacement ? site + 5 + *displacement : std::uintptr_t{};
		};
		const auto site_a = block_a + 0x17, site_b = block_b + 0x2d;
		if ( call_target(site_a) != target || call_target(site_b) != target ) return;
		max_alpha = *maximum;
		if ( !first->bound( ) && !first->bind( *module, site_a - module->base, target, reinterpret_cast<std::uintptr_t>( &build_flash ) ) ) return;
		if ( !second->bound( ) && !second->bind( *module, site_b - module->base, target, reinterpret_cast<std::uintptr_t>( &build_flash ) ) ) return;
		original.store( reinterpret_cast<build_fn>( target ), std::memory_order_release );
		if ( !first->set_enabled( true ) || !second->set_enabled( true ) )
		{
			( void )first->restore( );
			( void )second->restore( );
			return;
		}
		ready = true;
		velocity::debug::log( "flash_runtime_ready" );
		std::fprintf( stderr,
					  "[velocity] native flash builder attached at two verified aligned call operands\n" );
	}
} // namespace velocity::game
