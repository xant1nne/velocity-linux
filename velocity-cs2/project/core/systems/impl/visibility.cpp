
// ================================================================================
// Official Telegram Bot: t.me/imguisource_bot
// Official Channels:
// 1. ImGui Source -> t.me/ImGui_Source_FIXNEY
// 2. shit src 🧨 -> t.me/il2cpp_src
// ================================================================================

#include <core/systems/visibility.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/cstypes.hpp>
#include <utilities/memory/memory.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace velocity::game {
	namespace {
		struct visibility_sample {
			std::atomic<std::uint64_t> revision{ }, key{ }, time{ };
			std::atomic<bool> visible{ };

			void publish( std::uint64_t identity, std::uint64_t now, bool value )
			{
				revision.fetch_add( 1 );
				key.store( identity );
				time.store( now );
				visible.store( value );
				revision.fetch_add( 1 );
			}
			bool read( std::uint64_t identity, std::uint64_t now ) const
			{
				const auto before = revision.load( );
				if ( before & 1 )
				{
					return false;
				}
				const auto actual = key.load( ), timestamp = time.load( );
				const auto value = visible.load( );
				return revision.load( ) == before && actual == identity && now >= timestamp && now - timestamp <= 250 &&
					   value;
			}
		};
		std::array<visibility_sample, 65> samples;
		std::uint64_t now_ms( )
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(
					   std::chrono::steady_clock::now( ).time_since_epoch( ) )
				.count( );
		}
		bool visible( const math::vector3& camera, const math::vector3& head, std::uintptr_t target,
					  std::uintptr_t viewer )
		{
			auto start = camera;
			for ( int i = 0; i < 3; ++i )
			{
				const auto result = trace_line( start, head, viewer );
				if ( !result )
				{
					return false;
				}
				if ( result->hit_entity == target || result->fraction > .97f )
				{
					return true;
				}
				if ( !result->hit_entity )
				{
					return false;
				}
				const auto layout = current_player_bindings( );
				if ( !layout ) return false;
				const auto hp = memory::safe_read<int>( result->hit_entity + layout->health ).value_or( 0 );
				if ( hp <= 0 || hp > 100 )
				{
					return false;
				}
				viewer = result->hit_entity;
				start = result->end + ( head - start ).normalized( );
			}
			return false;
		}
	} // namespace
	void update_player_visibility( const math::vector3& camera, std::uint32_t viewer_handle )
	{
		const auto entities = runtime_entities( );
		const auto layout = current_player_bindings( );
		const auto viewer = entities ? entities->by_handle( viewer_handle ) : std::nullopt;
		if ( !entities || !layout || !viewer || !tracing_bound( ) || !std::isfinite( camera.x ) ||
			 !std::isfinite( camera.y ) || !std::isfinite( camera.z ) )
		{
			return;
		}
		static unsigned cursor = 1;
		const auto now = now_ms( );
		unsigned queried = 0;
		for ( unsigned scanned = 0; scanned < 64 && queried < 4; ++scanned )
		{
			const auto index = cursor;
			cursor = cursor == 64 ? 1 : cursor + 1;
			const auto controller = entities->by_index( index );
			if ( !controller || memory::safe_read<std::uintptr_t>( controller->object ) !=
									layout->controller_vtable )
			{
				continue;
			}
			const auto handle =
				memory::safe_read<std::uint32_t>( controller->object + layout->pawn_handle ).value_or( 0xffffffff );
			if ( handle == viewer_handle )
			{
				continue;
			}
			const auto pawn = entities->by_handle( handle );
			if ( !pawn ||
				 memory::safe_read<std::uintptr_t>( pawn->object ) != layout->pawn_vtable ||
				 memory::safe_read<int>( pawn->object + layout->health ).value_or( 0 ) <= 0 )
			{
				continue;
			}
			const auto node = memory::safe_read<std::uintptr_t>( pawn->object + layout->scene ).value_or( 0 );
			if ( !node )
			{
				continue;
			}
			const auto cache =
				memory::safe_read<std::uintptr_t>( node + layout->bones.cache )
					.value_or( 0 );
			const auto count =
				memory::safe_read<std::uint16_t>( node + layout->bones.count )
					.value_or( 0 );
			const auto position = memory::safe_read<math::vector3>( node + layout->origin );
			if ( !cache || count <= cstypes::bone_ids::head || count > 1024 || !position )
			{
				continue;
			}
			const auto head = memory::safe_read<math::vector3>( cache + cstypes::bone_ids::head * layout->bones.stride + layout->bones.position );
			if ( !head || !std::isfinite( head->x ) || !std::isfinite( head->y ) || !std::isfinite( head->z ) ||
				 ( *head - *position ).length_sqr( ) > 1000000.f )
			{
				continue;
			}
			const bool result = visible( camera, *head, pawn->object, viewer->object );
			const auto identity = ( std::uint64_t( viewer_handle ) << 32 ) | handle;
			samples[ index ].publish( identity, now, result );
			++queried;
		}
	}
	bool player_visible( std::uint32_t controller, std::uint32_t pawn, std::uint32_t viewer )
	{
		const auto index = controller & 0x7fff;
		if ( index == 0 || index >= samples.size( ) )
		{
			return false;
		}
		return samples[ index ].read( ( std::uint64_t( viewer ) << 32 ) | pawn, now_ms( ) );
	}
} // namespace velocity::game
