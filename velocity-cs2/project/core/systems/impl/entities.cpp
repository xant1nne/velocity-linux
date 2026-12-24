
// ================================================================================
// Find more on @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#include <core/systems/schemas.hpp>
#include <core/systems/entities.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <core/systems/entity_discovery.hpp>
#include <core/systems/round_context.hpp>
#include <atomic>
#include <utilities/addresses/runtime_data.hpp>
#include <core/systems/convars.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <cstdio>
#include <cstdlib>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <cmath>
#include <dlfcn.h>
#include <limits>
#include <utilities/atomic_snapshot.hpp>
namespace velocity::game {
	namespace {
		std::atomic<std::uint64_t> entity_epoch{};
		std::atomic<bool> entity_ready{};
		entity_bindings bindings;
		bool legacy_compatible{};
		std::optional<memory::module> entity_module;
		std::array<hooking::dispatch*, 2> lifecycle_hooks{ new hooking::dispatch, new hooking::dispatch };
		using entity_callback = void ( * )( std::uintptr_t, std::uintptr_t, std::uint32_t );
		void entity_added( std::uintptr_t system, std::uintptr_t entity, std::uint32_t handle )
		{
			reinterpret_cast<entity_callback>( lifecycle_hooks[ 0 ]->original( ) )( system, entity, handle );
			entity_epoch.fetch_add( 1, std::memory_order_acq_rel );
		}
		void entity_removed( std::uintptr_t system, std::uintptr_t entity, std::uint32_t handle )
		{
			reinterpret_cast<entity_callback>( lifecycle_hooks[ 1 ]->original( ) )( system, entity, handle );
			entity_epoch.fetch_add( 1, std::memory_order_acq_rel );
		}

		template <class T> std::optional<T> field( std::uintptr_t object, std::uint32_t offset )
		{
			if ( !object || offset > std::numeric_limits<std::uintptr_t>::max( ) - object )
			{
				return { };
			}
			return memory::safe_read<T>( object + offset );
		}

		struct published_local {
			std::chrono::steady_clock::time_point captured{};
			std::optional<local_player> value;
		};
		atomic_snapshot<published_local> published_snapshot;
		std::chrono::steady_clock::time_point next_capture{ };
		std::uintptr_t runtime_entity_system( )
		{
			if ( !entity_ready.load( std::memory_order_acquire ) ) return 0;
			const auto system = memory::safe_read<std::uintptr_t>( bindings.storage ).value_or( 0 );
			return system && memory::safe_read<std::uintptr_t>( system ) == bindings.system_vtable ? system : 0;
		}

	} // namespace
	entity_view::entity_view( std::uintptr_t system ) : entity_view( system, entity_ready.load( std::memory_order_acquire ) ? bindings.identities : entity_layout{} ) {}
	entity_view::entity_view( std::uintptr_t system, const entity_layout& layout ) : layout_( layout )
	{
		if ( !system || !valid_entity_layout( layout_ ) ) return;
		const auto size = layout_.chunks_count * sizeof( std::uintptr_t );
		if ( system > std::numeric_limits<std::uintptr_t>::max( ) - layout_.chunks_offset - size ) return;
		valid_ = memory::copy_read( system + layout_.chunks_offset, chunks_.data( ), size );
	}
	std::optional<entity_record> entity_view::at( std::uint32_t index ) const
	{
		if ( !valid_ || index > layout_.index_mask ) return {};
		const auto chunk = chunks_[ index >> layout_.chunk_shift ];
		const auto offset = std::size_t( index & ( ( 1u << layout_.chunk_shift ) - 1 ) ) * layout_.entry_size;
		const auto prefix_size = layout_.handle_offset + sizeof( std::uint32_t );
		if ( !chunk || chunk > std::numeric_limits<std::uintptr_t>::max( ) - offset - prefix_size ) return {};
		const auto identity = chunk + offset;
		std::array<std::byte, 512> prefix;
		if ( !memory::copy_read( identity, prefix.data( ), prefix_size ) ) return {};
		std::uintptr_t object{};
		std::uint32_t handle{};
		std::memcpy( &object, prefix.data( ), sizeof( object ) );
		std::memcpy( &handle, prefix.data( ) + layout_.handle_offset, sizeof( handle ) );
		if ( !object || handle >= 0xfffffffe || ( handle & layout_.index_mask ) != index ) return {};
		return entity_record{ object, identity, handle };
	}
	std::vector<entity_record> entity_view::records( ) const
	{
		std::vector<entity_record> result;
		if ( !valid_ ) return result;
		result.reserve( 1024 );
		const auto entries = 1u << layout_.chunk_shift;
		// Reuse bounded scratch per thread rather than allocate on every ESP scan.
		thread_local std::vector<std::byte> block;
		block.resize( std::size_t( entries ) * layout_.entry_size );
		for ( unsigned chunk = 0; chunk < layout_.chunks_count; ++chunk )
		{
			const auto address = chunks_[ chunk ];
			if ( !address || !memory::copy_read( address, block.data( ), block.size( ) ) ) continue;
			for ( unsigned slot = 0; slot < entries; ++slot )
			{
				const auto index = chunk * entries + slot;
				if ( index > layout_.maximum_index ) continue;
				std::uintptr_t object{};
				std::uint32_t handle{};
				const auto offset = std::size_t( slot ) * layout_.entry_size;
				std::memcpy( &object, block.data( ) + offset, sizeof( object ) );
				std::memcpy( &handle, block.data( ) + offset + layout_.handle_offset, sizeof( handle ) );
				if ( object && handle < 0xfffffffe && ( handle & layout_.index_mask ) == index ) result.push_back( { object, address + offset, handle } );
			}
		}
		return result;
	}
	std::optional<entity_record> entity_view::by_index( int index ) const
	{
		return index < 0 || !valid_ || std::uint32_t( index ) > layout_.maximum_index ? std::nullopt : at( static_cast<std::uint32_t>( index ) );
	}
	std::array<entity_record, 64> entity_view::player_slots( ) const
	{
		std::array<entity_record, 64> result{};
		if ( !valid_ ) return result;
		std::array<std::byte, 64 * 512> block;
		const auto entries = 1u << layout_.chunk_shift;
		for ( unsigned index = 1; index <= 64 && index <= layout_.maximum_index; ) {
			const auto chunk = index >> layout_.chunk_shift;
			const auto slot = index & ( entries - 1 );
			const auto count = std::min( { entries - slot, 65u - index, layout_.maximum_index - index + 1 } );
			const auto base = chunks_[chunk];
			const auto offset = std::size_t(slot) * layout_.entry_size;
			const auto size = std::size_t(count) * layout_.entry_size;
			if ( base && base <= UINTPTR_MAX - offset && memory::copy_read( base + offset, block.data(), size ) ) {
				for ( unsigned j = 0; j < count; ++j ) {
					const auto off = std::size_t(j) * layout_.entry_size;
					std::uintptr_t object{}; std::uint32_t handle{};
					std::memcpy( &object, block.data()+off, sizeof object );
					std::memcpy( &handle, block.data()+off+layout_.handle_offset, sizeof handle );
					if ( object && handle < 0xfffffffe && ( handle & layout_.index_mask ) == index+j )
						result[index+j-1] = { object, base+offset+off, handle };
				}
			} else if ( base ) {
				// Preserve individual reads if a mapping ends within the range.
				for ( unsigned j = 0; j < count; ++j ) if ( const auto item = at(index+j) ) result[index+j-1] = *item;
			}
			index += count;
		}
		return result;
	}
	std::optional<entity_record> entity_view::by_handle( std::uint32_t handle ) const
	{
		if ( !valid_ || handle >= 0xfffffffe ) return {};
		const auto result = at( handle & layout_.index_mask );
		return result && result->handle == handle ? result : std::nullopt;
	}
	std::optional<local_player> read_local_player( const entity_view& entities, const player_layout& layout )
	{
		if ( !entities.valid( ) || !layout.controller_vtable || !layout.pawn_vtable )
		{
			return { };
		}
		std::optional<entity_record> controller;
		for ( const auto& candidate : entities.player_slots() )
		{
			if ( !candidate.object )
			{
				continue;
			}
			if ( memory::safe_read<std::uintptr_t>( candidate.object ).value_or( 0 ) != layout.controller_vtable )
			{
				continue;
			}
			const auto local = field<std::uint8_t>( candidate.object, layout.local );
			if ( !local || *local > 1 )
			{
				return { };
			}
			if ( !*local )
			{
				continue;
			}
			if ( controller )
			{
				return { };
			}
			controller = candidate;
		}
		if ( !controller )
		{
			return { };
		}
		const auto handle = field<std::uint32_t>( controller->object, layout.pawn_handle );
		if ( !handle )
		{
			return { };
		}
		const auto pawn = entities.by_handle( *handle );
		if ( !pawn )
		{
			return { };
		}
		if ( memory::safe_read<std::uintptr_t>( pawn->object ).value_or( 0 ) != layout.pawn_vtable )
		{
			return { };
		}
		const auto health = field<int>( pawn->object, layout.health );
		const auto life = field<std::uint8_t>( pawn->object, layout.life_state );
		const auto team = field<std::uint8_t>( pawn->object, layout.team );
		const auto velocity = field<math::vector3>( pawn->object, layout.velocity );
		const auto scoped = field<std::uint8_t>( pawn->object, layout.scoped );
		if ( !health || !life || !team || !velocity || !scoped || *scoped > 1 || *life > 2 || *health < 0 ||
			 *health > 10000 || *team > 3 )
		{
			return { };
		}
		if ( !std::isfinite( velocity->x ) || !std::isfinite( velocity->y ) || !std::isfinite( velocity->z ) ||
			 velocity->length_sqr( ) > 1e10f )
		{
			return { };
		}
		const auto still_controller = entities.by_handle( controller->handle ),
				   still_pawn = entities.by_handle( *handle );
		if ( !still_controller || !still_pawn || still_controller->object != controller->object ||
			 still_pawn->object != pawn->object )
		{
			return { };
		}
		if ( field<std::uint32_t>( controller->object, layout.pawn_handle ) != handle ||
			 field<std::uint8_t>( controller->object, layout.local ) != std::optional<std::uint8_t>{ 1 } )
		{
			return { };
		}
		local_player result{ controller->handle, *handle, *health, *team, *life, bool( *scoped ), *velocity };
		result.view_team = result.team;
		if ( !result.alive( ) && layout.observer_pawn && layout.observer_services && layout.observer_target &&
			 layout.pawn_controller )
		{
			const auto observer_handle = field<std::uint32_t>( controller->object, layout.observer_pawn ).value_or( 0 );
			if ( auto observer = entities.by_handle( observer_handle ); observer && observer_handle )
			{
				const auto services = field<std::uintptr_t>( observer->object, layout.observer_services ).value_or( 0 );
				const auto target_handle = field<std::uint32_t>( services, layout.observer_target ).value_or( 0 );
				if ( auto target = entities.by_handle( target_handle );
					 target && target_handle &&
					 memory::safe_read<std::uintptr_t>( target->object ).value_or( 0 ) == layout.pawn_vtable )
				{
					const auto target_team = field<std::uint8_t>( target->object, layout.team ).value_or( 0 );
					const auto target_controller =
						field<std::uint32_t>( target->object, layout.pawn_controller ).value_or( 0 );
					const auto observer_now = entities.by_handle( observer_handle ),
							   target_now = entities.by_handle( target_handle );
					if ( target_team >= 2 && target_team <= 3 && observer_now && target_now &&
						 observer_now->object == observer->object && target_now->object == target->object &&
						 field<std::uint32_t>( controller->object, layout.observer_pawn ) == observer_handle &&
						 field<std::uintptr_t>( observer->object, layout.observer_services ) == services &&
						 field<std::uint32_t>( services, layout.observer_target ) == target_handle )
					{
						result.observer_handle = target_handle;
						result.view_team = target_team;
						if ( auto owner = entities.by_handle( target_controller );
							 owner && target_controller &&
							 memory::safe_read<std::uintptr_t>( owner->object ).value_or( 0 ) ==
								 layout.controller_vtable &&
							 field<std::uint32_t>( owner->object, layout.pawn_handle ) == target_handle )
						{
							result.observer_controller_handle = target_controller;
						}
					}
				}
			}
		}
		return result;
	}
	std::vector<spectator_frame> read_spectators( const entity_view& entities, const spectator_layout& layout,
												  const local_player& local )
	{
		std::vector<spectator_frame> result;
		if ( !entities.valid( ) || local.game_phase < 0 || local.game_phase >= 4 || !layout.controller_vtable ||
			 !layout.pawn_vtable )
		{
			return result;
		}
		const auto self = entities.by_handle( local.controller_handle );
		if ( !self || memory::safe_read<std::uintptr_t>( self->object ).value_or( 0 ) != layout.controller_vtable )
		{
			return result;
		}
		const auto view_handle = local.observer_handle ? local.observer_controller_handle : local.controller_handle;
		const auto view_controller = entities.by_handle( view_handle ),
				   view_pawn = entities.by_handle( local.view_pawn( ) );
		if ( !view_handle || !view_controller || !view_pawn ||
			 memory::safe_read<std::uintptr_t>( view_controller->object ).value_or( 0 ) != layout.controller_vtable ||
			 memory::safe_read<std::uintptr_t>( view_pawn->object ).value_or( 0 ) != layout.pawn_vtable ||
			 field<std::uint32_t>( view_controller->object, layout.pawn_handle ) != local.view_pawn( ) )
		{
			return result;
		}
		result.reserve( 32 );
		for ( int index = 1; index <= 64 && result.size( ) < 32; index++ )
		{
			const auto controller = entities.by_index( index );
			if ( !controller || controller->handle == local.controller_handle || controller->handle == view_handle ||
				 memory::safe_read<std::uintptr_t>( controller->object ).value_or( 0 ) != layout.controller_vtable ||
				 field<std::uint8_t>( controller->object, layout.alive ) != std::optional<std::uint8_t>{ 0 } )
			{
				continue;
			}
			const auto observer_handle = field<std::uint32_t>( controller->object, layout.observer_pawn ).value_or( 0 );
			if ( !observer_handle )
			{
				continue;
			}
			const auto observer = entities.by_handle( observer_handle );
			if ( !observer )
			{
				continue;
			}
			const auto services = field<std::uintptr_t>( observer->object, layout.observer_services ).value_or( 0 );
			const auto target = field<std::uint32_t>( services, layout.observer_target ).value_or( 0 );
			if ( !services || target != local.view_pawn( ) )
			{
				continue;
			}
			const auto name_ptr = field<std::uintptr_t>( controller->object, layout.name ).value_or( 0 );
			if ( !name_ptr )
			{
				continue;
			}
			auto name = memory::read_string( name_ptr, 127 );
			if ( name.empty( ) )
			{
				continue;
			}
			for ( auto& c : name )
			{
				if ( c >= 'A' && c <= 'Z' )
				{
					c = char( c - 'A' + 'a' );
				}
			}
			const auto steam_id = field<std::uint64_t>( controller->object, layout.steam_id ).value_or( 0 );
			const auto current = entities.by_handle( controller->handle ),
					   observer_now = entities.by_handle( observer_handle ), target_now = entities.by_handle( target );
			if ( !current || !observer_now || !target_now || current->object != controller->object ||
				 observer_now->object != observer->object || target_now->object != view_pawn->object ||
				 field<std::uint32_t>( controller->object, layout.observer_pawn ) != observer_handle ||
				 field<std::uint8_t>( controller->object, layout.alive ) != std::optional<std::uint8_t>{ 0 } ||
				 field<std::uintptr_t>( observer->object, layout.observer_services ) != services ||
				 field<std::uint32_t>( services, layout.observer_target ) != target ||
				 field<std::uintptr_t>( controller->object, layout.name ) != name_ptr )
			{
				continue;
			}
			result.push_back( { controller->handle, steam_id, std::move( name ) } );
		}
		const auto self_now = entities.by_handle( local.controller_handle ),
				   owner_now = entities.by_handle( view_handle ), pawn_now = entities.by_handle( local.view_pawn( ) );
		if ( !self_now || self_now->object != self->object || !owner_now || !pawn_now ||
			 owner_now->object != view_controller->object || pawn_now->object != view_pawn->object ||
			 field<std::uint32_t>( view_controller->object, layout.pawn_handle ) != local.view_pawn( ) )
		{
			result.clear( );
		}
		return result;
	}
	std::optional<projectile_frame> read_projectile( const entity_view& entities, const entity_record& entity,
													 std::uintptr_t base, const math::vector3& camera )
	{
		const auto table = memory::safe_read<std::uintptr_t>( entity.object ).value_or( 0 );
		if ( table < base )
		{
			return { };
		}
		const auto& bindings = linux_visual_data::projectile_bindings;
		const auto binding = std::lower_bound( bindings.begin( ), bindings.end( ), table - base,
											   []( const auto& b, std::uintptr_t v ) { return b.vtable_rva < v; } );
		if ( binding == bindings.end( ) || binding->vtable_rva != table - base )
		{
			return { };
		}
		const auto node =
			field<std::uintptr_t>( entity.object, systems::schemas::lookup( "C_BaseEntity", "m_pGameSceneNode" ) )
				.value_or( 0 );
		if ( !node || field<std::uint8_t>( node, systems::schemas::lookup( "CGameSceneNode", "m_bDormant" ) ) !=
						  std::optional<std::uint8_t>{ 0 } )
		{
			return { };
		}
		const auto origin =
			field<math::vector3>( node, systems::schemas::lookup( "CGameSceneNode", "m_vecAbsOrigin" ) );
		if ( !origin || !std::isfinite( origin->x ) || !std::isfinite( origin->y ) || !std::isfinite( origin->z ) ||
			 origin->length_sqr( ) > 1e12f || !std::isfinite( camera.x ) || !std::isfinite( camera.y ) ||
			 !std::isfinite( camera.z ) )
		{
			return { };
		}
		projectile_frame result{ entity.handle, binding->group, *origin, camera.distance( *origin ) * .01905f };
		if ( result.group < 2 )
		{
			auto tick = field<int>(
				entity.object, systems::schemas::lookup( "C_BaseCSGrenadeProjectile", "m_nExplodeEffectTickBegin" ) );
			if ( !tick )
			{
				return { };
			}
			result.detonated = *tick > 0;
		}
		else if ( result.group == 2 )
		{
			auto tick = field<int>( entity.object,
									systems::schemas::lookup( "C_SmokeGrenadeProjectile", "m_nSmokeEffectTickBegin" ) );
			auto active = field<std::uint8_t>(
				entity.object, systems::schemas::lookup( "C_SmokeGrenadeProjectile", "m_bDidSmokeEffect" ) );
			if ( !tick || !active || *active > 1 )
			{
				return { };
			}
			result.effect_tick = *tick;
			result.smoke_active = *active;
		}
		else if ( result.group == 4 )
		{
			auto tick =
				field<int>( entity.object, systems::schemas::lookup( "C_DecoyProjectile", "m_nDecoyShotTick" ) );
			if ( !tick )
			{
				return { };
			}
			result.effect_tick = *tick;
		}
		const auto current = entities.by_handle( entity.handle );
		if ( !current || current->object != entity.object ||
			 field<std::uintptr_t>( entity.object, systems::schemas::lookup( "C_BaseEntity", "m_pGameSceneNode" ) ) !=
				 node )
		{
			return { };
		}
		return result;
	}
	std::optional<inferno_frame> read_inferno( const entity_view& entities, const entity_record& entity,
											   std::uintptr_t base )
	{
		if ( !base || memory::safe_read<std::uintptr_t>( entity.object ).value_or( 0 ) !=
						  base + linux_visual_data::inferno_vtable_rva )
		{
			return { };
		}
		constexpr auto count_offset = systems::schemas::lookup( "C_Inferno", "m_drawableCount" ),
					   burning_offset = systems::schemas::lookup( "C_Inferno", "m_bFireIsBurning" ),
					   life_offset = systems::schemas::lookup( "C_Inferno", "m_nFireLifetime" );
		static_assert( count_offset && burning_offset && life_offset );
		const auto count = field<int>( entity.object, count_offset );
		const auto life = field<float>( entity.object, life_offset );
		const auto node =
			field<std::uintptr_t>( entity.object, systems::schemas::lookup( "C_BaseEntity", "m_pGameSceneNode" ) )
				.value_or( 0 );
		if ( !count || *count < 0 || *count > 64 || !life || !std::isfinite( *life ) || *life <= 0 || *life > 120 ||
			 !node ||
			 field<std::uint8_t>( node, systems::schemas::lookup( "CGameSceneNode", "m_bDormant" ) ) !=
				 std::optional<std::uint8_t>{ 0 } )
		{
			return { };
		}
		std::array<std::byte, 64 * linux_visual_data::inferno_patch_stride> raw{ };
		std::array<std::uint8_t, 64> burning{ };
		if ( *count && ( !memory::copy_read( entity.object + linux_visual_data::inferno_patches_offset, raw.data( ),
											 *count * linux_visual_data::inferno_patch_stride ) ||
						 !memory::copy_read( entity.object + burning_offset, burning.data( ), *count ) ) )
		{
			return { };
		}
		inferno_frame result;
		result.handle = entity.handle;
		result.count = *count;
		result.lifetime = *life;
		for ( int i = 0; i < *count; i++ )
		{
			auto& p = result.patches[ i ];
			if ( burning[ i ] > 1 )
			{
				return { };
			}
			p.burning = burning[ i ];
			if ( !p.burning )
			{
				continue;
			}
			const auto* data = raw.data( ) + i * linux_visual_data::inferno_patch_stride;
			std::memcpy( &p.position, data, sizeof( p.position ) );
			std::memcpy( &p.radius, data + linux_visual_data::inferno_radius_offset, 4 );
			std::memcpy( &p.target_radius, data + linux_visual_data::inferno_target_radius_offset, 4 );
			std::memcpy( p.traces.data( ), data + linux_visual_data::inferno_traces_offset, sizeof( p.traces ) );
			if ( !std::isfinite( p.position.x ) || !std::isfinite( p.position.y ) || !std::isfinite( p.position.z ) ||
				 p.position.length_sqr( ) > 1e12f || !std::isfinite( p.radius ) || !std::isfinite( p.target_radius ) ||
				 p.radius < 0 || p.radius > 2048 || p.target_radius < 0 || p.target_radius > 2048 )
			{
				return { };
			}
			for ( float t : p.traces )
			{
				if ( !std::isfinite( t ) || t < 0 || t > 1.001f )
				{
					return { };
				}
			}
		}
		const auto current = entities.by_handle( entity.handle );
		if ( !current || current->object != entity.object || field<int>( entity.object, count_offset ) != count ||
			 field<std::uintptr_t>( entity.object, systems::schemas::lookup( "C_BaseEntity", "m_pGameSceneNode" ) ) !=
				 node )
		{
			return { };
		}
		return result;
	}
	std::optional<float> read_current_time( std::uintptr_t storage )
	{
		return read_current_time( storage, linux_visual_data::current_time_offset );
	}
	std::optional<float> read_current_time( std::uintptr_t storage, std::uint32_t offset )
	{
		auto pointer = memory::safe_read<std::uintptr_t>( storage );
		if ( !pointer || !*pointer )
		{
			return { };
		}
		auto now = field<float>( *pointer, offset );
		if ( !now || !std::isfinite( *now ) || *now < 0 || *now > 1e8f ||
			 memory::safe_read<std::uintptr_t>( storage ) != pointer )
		{
			return { };
		}
		return now;
	}
	std::optional<bomb_frame> read_bomb( const entity_view& entities, const entity_record& bomb, std::uintptr_t base,
										 float now )
	{
		if ( !std::isfinite( now ) || now < 0 ||
			 memory::safe_read<std::uintptr_t>( bomb.object ).value_or( 0 ) !=
				 base + linux_visual_data::bomb_vtable_rva )
		{
			return { };
		}
		const auto blow = field<float>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_flC4Blow" ) ),
				   length = field<float>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_flTimerLength" ) );
		const auto exploded =
					   field<std::uint8_t>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_bHasExploded" ) ),
				   defused =
					   field<std::uint8_t>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_bBombDefused" ) ),
				   defusing =
					   field<std::uint8_t>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_bBeingDefused" ) );
		const auto site = field<int>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_nBombSite" ) );
		if ( !blow || !length || !exploded || !defused || !defusing || !site || !std::isfinite( *blow ) ||
			 !std::isfinite( *length ) || *blow <= 0 || *length <= 0 || *length > 1000 || *exploded > 1 ||
			 *defused > 1 || *defusing > 1 || *site < 0 || *site > 1 || *defused )
		{
			return { };
		}
		const float remaining = *blow - now;
		const bool exploding = *exploded || remaining <= 0;
		if ( ( exploding && remaining < -2.f ) || remaining > *length + 1.f )
		{
			return { };
		}
		const auto current = entities.by_handle( bomb.handle );
		if ( !current || current->object != bomb.object ||
			 field<float>( bomb.object, systems::schemas::lookup( "C_PlantedC4", "m_flC4Blow" ) ) != blow )
		{
			return { };
		}
		return bomb_frame{ bomb.handle, *site, remaining, *length, exploding, bool( *defusing ) };
	}
	std::optional<rules_frame> read_game_rules( const entity_view& entities, const entity_record& proxy, std::uintptr_t base )
	{
		const rules_layout layout{ base + linux_visual_data::rules_proxy_vtable_rva, base + linux_visual_data::rules_vtable_rva, linux_visual_data::rules_pointer_offset,
			systems::schemas::lookup( "C_CSGameRules", "m_gamePhase" ), systems::schemas::lookup( "C_CSGameRules", "m_bTeamIntroPeriod" ),
			systems::schemas::lookup( "C_CSGameRules", "m_bFreezePeriod" ), systems::schemas::lookup( "C_CSGameRules", "m_fRoundStartTime" ) };
		return read_game_rules( entities, proxy, layout );
	}
	std::optional<rules_frame> read_game_rules( const entity_view& entities, const entity_record& proxy,
												const rules_layout& layout )
	{
		if ( memory::safe_read<std::uintptr_t>( proxy.object ).value_or( 0 ) !=
			 layout.proxy_vtable )
		{
			return { };
		}
		auto pointer = field<std::uintptr_t>( proxy.object, layout.pointer ).value_or( 0 );
		if ( !pointer ||
			 memory::safe_read<std::uintptr_t>( pointer ).value_or( 0 ) != layout.rules_vtable )
		{
			return { };
		}
		auto phase = field<int>( pointer, layout.phase );
		auto intro = field<std::uint8_t>( pointer, layout.intro );
		const auto freeze = field<std::uint8_t>( pointer, layout.freeze );
		const auto start = field<float>( pointer, layout.round_start );
		if ( !phase || !intro || !freeze || !start || *phase < 0 || *phase > 64 || *intro > 1 || *freeze > 1 ||
			 !std::isfinite( *start ) )
		{
			return { };
		}
		auto current = entities.by_handle( proxy.handle );
		if ( !current || current->object != proxy.object ||
			 field<std::uintptr_t>( proxy.object, layout.pointer ) != pointer )
		{
			return { };
		}
		return rules_frame{ *phase, bool( *intro ), bool( *freeze ), *start };
	}
	std::size_t reveal_enemy_radar( const entity_view& entities, const player_layout& layout,
									const local_player& local )
	{
		if ( !entities.valid( ) || !local.alive( ) || local.team < 2 || local.team > 3 || !layout.spotted )
		{
			return 0;
		}
		std::size_t count = 0;
		for ( int index = 1; index <= 64; index++ )
		{
			const auto controller = entities.by_index( index );
			if ( !controller )
			{
				continue;
			}
			if ( memory::safe_read<std::uintptr_t>( controller->object ).value_or( 0 ) != layout.controller_vtable )
			{
				continue;
			}
			const auto handle = field<std::uint32_t>( controller->object, layout.pawn_handle );
			if ( !handle || *handle == local.pawn_handle )
			{
				continue;
			}
			const auto pawn = entities.by_handle( *handle );
			if ( !pawn )
			{
				continue;
			}
			if ( memory::safe_read<std::uintptr_t>( pawn->object ).value_or( 0 ) != layout.pawn_vtable )
			{
				continue;
			}
			const auto team = field<std::uint8_t>( pawn->object, layout.team );
			const auto health = field<int>( pawn->object, layout.health );
			const auto life = field<std::uint8_t>( pawn->object, layout.life_state );
			const auto spotted = field<std::uint8_t>( pawn->object, layout.spotted );
			if ( !team || *team < 2 || *team > 3 || !local.other_team( *team ) || !health || *health <= 0 || !life ||
				 *life != 0 || !spotted || *spotted > 1 )
			{
				continue;
			}
			const auto still_pawn = entities.by_handle( *handle ),
					   still_controller = entities.by_handle( controller->handle );
			if ( !still_pawn || !still_controller || still_pawn->object != pawn->object ||
				 still_controller->object != controller->object )
			{
				continue;
			}
			if ( field<std::uint32_t>( controller->object, layout.pawn_handle ) != handle )
			{
				continue;
			}
			if ( pawn->object > std::numeric_limits<std::uintptr_t>::max( ) - layout.spotted )
			{
				continue;
			}
			count += memory::safe_write( pawn->object + layout.spotted, std::uint8_t{ 1 } );
		}
		return count;
	}
	std::uint64_t entity_generation( ) { return entity_epoch.load( std::memory_order_acquire ); }
	void poll_entity_bindings( )
	{
		if ( entity_ready.load( std::memory_order_acquire ) ) return;
		static std::uintptr_t rejected_base{};
		static std::string rejected_build;
		const auto module = memory::find_module( "libclient.so" );
		if ( !module || ( module->base == rejected_base && module->build_id == rejected_build ) ) return;
		auto* held = dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
		if ( !held ) return;
		auto retained = memory::find_module( module->path );
		if ( !retained || retained->base != module->base || retained->build_id != module->build_id ) { dlclose( held ); return; }
		const auto started = std::chrono::steady_clock::now( );
		std::optional<entity_bindings> discovered;
		try { discovered = discover_entity_bindings( *retained ); }
		catch ( ... ) { dlclose( held ); throw; }
		if ( !discovered )
		{
			rejected_base = retained->base;
			rejected_build = retained->build_id;
			dlclose( held );
			return;
		}
		bindings = *discovered;
		legacy_compatible = retained->build_id == linux_runtime_data::client_build_id;
		entity_module = std::move( retained );
		// Retain the successful dlopen reference while these native callbacks exist.
		entity_ready.store( true, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native entity runtime bindings: chunks=%x/%u shift=%u mask=%x stride=%x handle=%x legacy=%d time=%.2f ms\n", bindings.identities.chunks_offset, bindings.identities.chunks_count, bindings.identities.chunk_shift, bindings.identities.index_mask, bindings.identities.entry_size, bindings.identities.handle_offset, int( legacy_compatible ), std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now( ) - started ).count( ) );
	}
	void poll_entity_lifecycle( )
	{
		if ( !entity_ready.load( std::memory_order_acquire ) || !entity_module ) return;
		if ( lifecycle_hooks[ 0 ]->active( ) && lifecycle_hooks[ 1 ]->active( ) ) return;
		const std::array slots{ bindings.add_slot, bindings.remove_slot };
		const std::array targets{ bindings.add, bindings.remove };
		const std::array callbacks{ reinterpret_cast<std::uintptr_t>( &entity_added ), reinterpret_cast<std::uintptr_t>( &entity_removed ) };
		for ( unsigned i = 0; i < lifecycle_hooks.size( ); ++i )
		{
			if ( lifecycle_hooks[ i ]->active( ) ) continue;
			if ( !lifecycle_hooks[ i ]->install_readonly( *entity_module, bindings.system_vtable - bindings.base + 8 * slots[ i ], targets[ i ], callbacks[ i ] ) ) return;
		}
		entity_epoch.fetch_add( 1, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native entity lifecycle attached through runtime vtable discovery: add_slot=%u remove_slot=%u\n", bindings.add_slot, bindings.remove_slot );
	}
	std::uintptr_t current_entity_system( )
	{
		if ( !client_base( ) ) return 0;
		return runtime_entity_system( );
	}
	void poll_local_player( bool reveal_radar )
	{
		const auto now = std::chrono::steady_clock::now( );
		if ( now < next_capture )
		{
			return;
		}
		next_capture = now + std::chrono::milliseconds( 16 );
		poll_convars( );

		const auto system = runtime_entity_system( );
		if ( !system ) { published_snapshot.publish( published_local{ now, {} } ); return; }
		const auto& layout = bindings.player;
		const entity_view entities( system, bindings.identities );
		auto snapshot = read_local_player( entities, layout );
		if ( snapshot )
		{
			snapshot->team_mode = latest_convars( ).team_mode( );
			snapshot->current_time = current_round_time( );
			if ( auto rules = current_round_rules( entities ) )
			{
				snapshot->in_cinematic = rules->cinematic( );
				snapshot->game_phase = rules->phase;
				snapshot->round_start = rules->round_start;
				snapshot->in_freezetime = rules->freezetime( snapshot->current_time );
			}
		}

		if ( snapshot && reveal_radar )
		{
			( void )reveal_enemy_radar( entities, layout, *snapshot );
		}
		if ( runtime_entity_system( ) != system ) snapshot.reset( );
		published_snapshot.publish( published_local{ now, snapshot } );

	}
	std::uintptr_t client_base( )
	{
		return entity_ready.load( std::memory_order_acquire ) && legacy_compatible ? bindings.base : 0;
	}
	std::optional<entity_view> current_entities( )
	{
		const auto system = current_entity_system( );
		return system ? std::optional{ entity_view( system, bindings.identities ) } : std::nullopt;
	}
	std::optional<entity_view> runtime_entities( )
	{
		const auto system = runtime_entity_system( );
		return system ? std::optional{ entity_view( system, bindings.identities ) } : std::nullopt;
	}
	std::optional<local_player> latest_local_player( )
	{
		const auto published = published_snapshot.read( );
		const auto now = std::chrono::steady_clock::now( );
		if ( published && now >= published->captured && now - published->captured <= std::chrono::milliseconds( 32 ) )
			return published->value;
		// The presentation thread can stall for longer than a game tick. Read a
		// fresh validated snapshot rather than dropping command processing or
		// reusing a stale freeze/death state until the next frame is presented.
		const auto system = runtime_entity_system( );
		if ( !system ) return {};
		struct fallback_snapshot { std::uintptr_t system{}; std::uint64_t epoch{}; std::chrono::steady_clock::time_point at{}; std::optional<local_player> value; };
		thread_local fallback_snapshot fallback;
		const auto epoch = entity_epoch.load( std::memory_order_acquire );
		if ( fallback.system == system && fallback.epoch == epoch && now >= fallback.at &&
			 now - fallback.at < std::chrono::milliseconds( 8 ) ) return fallback.value;
		const entity_view entities( system, bindings.identities );
		auto local = read_local_player( entities, bindings.player );
		if ( !local || runtime_entity_system( ) != system ) {
			fallback = { system, epoch, now, {} };
			return {};
		}
		local->team_mode = latest_convars( ).team_mode( );
		if ( published && published->value ) {
			if ( published->value->identity() == local->identity() ) {
				local->in_cinematic = published->value->in_cinematic;
				local->game_phase = published->value->game_phase;
				local->round_start = published->value->round_start;
				local->in_freezetime = published->value->in_freezetime;
			}
		}
		local->current_time = current_round_time( );
		if ( const auto rules = current_round_rules( entities ) ) {
			local->in_cinematic = rules->cinematic( );
			local->game_phase = rules->phase;
			local->round_start = rules->round_start;
			local->in_freezetime = rules->freezetime( local->current_time );
		} else if ( !published || !published->value || published->value->identity() != local->identity() ) return {};
		fallback = { system, epoch, now, local };
		return local;
	}
} // namespace velocity::game
