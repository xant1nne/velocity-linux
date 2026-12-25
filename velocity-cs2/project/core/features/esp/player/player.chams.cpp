
// ================================================================================
// TG: @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#include <core/features/esp/player/player.chams.hpp>
#include <core/features/esp/item/item.chams.hpp>
#include <core/features/esp/primitive_buffer.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/materials.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/features/esp/player/history_pose.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/history_timing.hpp>
#include <utilities/addresses/chams_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/debug_log.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <mutex>
#include <shared_mutex>
namespace features::esp::player {
	bool disable_scene_pvs( std::uintptr_t object )
	{
		const auto flags = object ? memory::safe_read<std::uint8_t>( object + linux_chams_data::pvs_flags_offset ) : std::nullopt;
		return flags && ( !( *flags & 8 ) || memory::safe_write<std::uint8_t>( object + linux_chams_data::pvs_flags_offset, *flags & ~8 ) );
	}

	namespace {
		std::array<hooking::dispatch*, 2> hooks{ new hooking::dispatch, new hooking::dispatch };
		std::array<hooking::relative_call*, 2> sort_hooks{ new hooking::relative_call, new hooking::relative_call };
		using mesh_create_fn = std::uintptr_t ( * )( std::uintptr_t, std::uintptr_t, const void*, const char*, std::uint64_t, std::uint64_t, std::uintptr_t );
		std::atomic<std::uintptr_t> sort_original{ };
		std::atomic<bool> attached{ };
		std::atomic<std::uintptr_t> client{ };
		std::atomic<std::shared_ptr<const memory::module>> item_client_module;
		std::atomic<std::uintptr_t> scene_base{ };
		std::atomic<std::uintptr_t> arms_table{}, weapon_table{};
		std::atomic<unsigned> revision{ }, enabled{ };
		std::atomic<std::uint32_t> viewer{ };
		std::atomic<int> view_team{ };
		std::atomic<bool> team_mode{ true };
		std::atomic<float> onshot_fade{ .8f };
		std::array<std::array<std::atomic<std::uint64_t>, 3>, int( chams_target::count )> layers;
		using clock = std::chrono::steady_clock;
		struct history_source {
			std::uintptr_t pawn{ }, node{ }, object{ }, model{ }, group{ }, callback{ };
			clock::time_point seen{ };
		};
		struct history_object {
			std::uintptr_t object{ }, pawn{ }, node{ }, model{ }, group{ };
			std::array<history_matrix, 128> matrices{ };
			int count{ };
			clock::time_point expires{ }, started{ };
		};
		std::shared_mutex history_mutex;
		std::array<std::mutex, 64> history_draw_mutex;
		std::unordered_map<std::uint32_t, history_source> history_sources;
		std::array<std::unordered_map<std::uint32_t, history_object>, 2> history_objects;
		std::vector<history_object> history_retired;
		std::atomic<unsigned> history_object_count{ };
		std::atomic<std::shared_ptr<const std::unordered_set<std::uintptr_t>>> history_addresses;
		std::atomic<std::shared_ptr<const std::unordered_set<std::uintptr_t>>> backtrack_addresses;
		std::atomic<std::uintptr_t> history_object_vtable{};

		// Called while holding history_mutex. Render workers only need the object
		// identities, so they do not have to lock or scan the history maps.
		void publish_history_addresses( )
		{
			auto addresses = std::make_shared<std::unordered_set<std::uintptr_t>>( );
			auto backtrack = std::make_shared<std::unordered_set<std::uintptr_t>>( );
			for ( const auto& kind : history_objects )
				for ( const auto& [handle, entry] : kind ) addresses->insert( entry.object );
			for ( const auto& [handle, entry] : history_objects[0] ) backtrack->insert( entry.object );
			for ( const auto& entry : history_retired ) addresses->insert( entry.object );
			backtrack_addresses.store( std::move( backtrack ), std::memory_order_release );
			history_addresses.store( std::move( addresses ), std::memory_order_release );
		}

		void capture_history_source( std::uint32_t handle, std::uintptr_t pawn, std::uintptr_t object,
			const velocity::game::player_esp_layout* player )
		{
			if ( !player ) return;
			{
				std::shared_lock lock( history_mutex );
				const auto it = history_sources.find( handle );
				if ( it != history_sources.end( ) && it->second.pawn == pawn && it->second.object == object &&
					 clock::now( ) - it->second.seen < std::chrono::milliseconds( 30 ) ) return;
				if ( it != history_sources.end( ) && it->second.pawn == pawn && it->second.object != object &&
					 clock::now( ) - it->second.seen < std::chrono::milliseconds( 250 ) ) return;
			}
			const auto model_state = systems::schemas::try_lookup( "CSkeletonInstance", fnv1a::runtime_hash( "m_modelState" ) );
			const auto model_field = systems::schemas::try_lookup( "CModelState", fnv1a::runtime_hash( "m_hModel" ) );
			const auto node = memory::safe_read<std::uintptr_t>( pawn + player->scene ).value_or( 0 );
			const auto model = node && model_state && model_field ? memory::safe_read<std::uintptr_t>( node + *model_state + *model_field ).value_or( 0 ) : 0;
			const auto group = memory::safe_read<std::uintptr_t>( object + 0xa8 ).value_or( 0 );
			const auto callback = memory::safe_read<std::uintptr_t>( object + 0x100 ).value_or( 0 );
			if ( !node || !model || !group || callback != node + 0x138 ) return;
			( void )disable_scene_pvs( object );
			std::lock_guard lock( history_mutex );
			history_sources[ handle ] = { pawn, node, object, model, group, callback, clock::now( ) };
		}

		bool is_history_object( std::uintptr_t object )
		{
			if ( !history_object_count.load( std::memory_order_acquire ) ) return false;
			const auto addresses = history_addresses.load( std::memory_order_acquire );
			return addresses && addresses->contains( object );
		}
		using generate_fn = void ( * )( std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t );
		void draw_history( std::uint32_t handle, std::uintptr_t pawn, std::uintptr_t source_object, unsigned mask, generate_fn original,
			std::uintptr_t descriptor, std::uintptr_t args, std::uintptr_t output )
		{
			const auto now = clock::now( );
			for ( unsigned kind = 0; kind < history_objects.size( ); ++kind )
			{
				const auto target = int( kind ? chams_target::onshot : chams_target::backtrack );
				if ( !( mask & ( 1u << target ) ) ) continue;
				std::lock_guard draw_lock( history_draw_mutex[ handle % history_draw_mutex.size( ) ] );
				std::optional<history_object> snapshot;
				{
					std::shared_lock lock( history_mutex );
					const auto source = history_sources.find( handle );
					if ( source == history_sources.end( ) || source->second.pawn != pawn || source->second.object != source_object ) continue;
					const auto it = history_objects[ kind ].find( handle );
					if ( it != history_objects[ kind ].end( ) && it->second.pawn == pawn && now < it->second.expires ) snapshot = it->second;
				}
				if ( !snapshot ) continue;
				const auto& entry = *snapshot;
				const auto scene_address = scene_base.load( std::memory_order_acquire );
				std::array<std::byte, 0x108> header{};
				if ( !scene_address || !memory::copy_read( entry.object, header.data( ), header.size( ) ) ) continue;
				const auto read_header = [ & ]<class T>( std::size_t offset ) { T value{}; std::memcpy( &value, header.data( ) + offset, sizeof( value ) ); return value; };
				if ( read_header.operator()<std::uintptr_t>( 0 ) != history_object_vtable.load( std::memory_order_acquire ) ||
					 read_header.operator()<std::uintptr_t>( 0xa8 ) != entry.group ||
					 read_header.operator()<std::uintptr_t>( 0x100 ) != entry.node + 0x138 ) continue;
				const auto count = read_header.operator()<int>( 0xc0 );
				const auto matrices = read_header.operator()<std::uintptr_t>( 0xc8 );
				if ( count <= 0 || count > entry.count || count > 128 || !matrices ||
					 !memory::copy_write( matrices, entry.matrices.data( ), count * sizeof( history_matrix ) ) ) continue;
				chams_config config; config.enabled = true;
				std::array<std::uintptr_t, 3> layer_materials{ };
				std::uint32_t available = 0;
				float fade = 1.f;
				if ( kind )
				{
					const auto total = std::chrono::duration<float>( entry.expires - entry.started ).count( );
					fade = total > 0.f ? std::clamp( std::chrono::duration<float>( entry.expires - now ).count( ) / total, 0.f, 1.f ) : 0.f;
				}
				for ( unsigned i = 0; i < 3; ++i )
				{
					const auto word = layers[ target ][ i ].load( std::memory_order_relaxed );
					auto color = std::uint32_t( word >> 8 );
					color = ( color & 0x00ffffffu ) | ( std::uint32_t( float( color >> 24 ) * fade ) << 24 );
					config.layers[ i ] = { bool( word & 1 ), int( ( word >> 1 ) & 31 ), color };
					const auto material = config.layers[ i ].material;
					if ( config.layers[ i ].enabled && material < k_cham_material_slots && ( layer_materials[ i ] = systems::materials::find_colored( material, color ) ) ) available |= 1u << material;
				}
				for ( const int pass : plan_chams( config, available ) )
				{
					if ( pass < 0 ) continue;
					const auto before = detail::read_primitive_buffer( output );
					if ( !before ) break;
					original( descriptor, entry.object, args, output );
					const auto after = detail::read_primitive_buffer( output );
					if ( !after || after->count( ) < before->count( ) ) break;
					for ( int i = before->count( ); i < after->count( ); ++i )
					{
						const auto primitive = after->at( i );
						const auto prim_col = 0x00ffffffu | ( config.layers[ pass ].color & 0xff000000u );
						( void )detail::replace_primitive( primitive, layer_materials[ pass ], prim_col );
						if ( auto value = memory::safe_read<detail::mesh_primitive>( primitive ) )
						{
							if ( kind ) {
								value->flags |= detail::primitive_draw_last;
								if ( value->draw_order < std::numeric_limits<std::int32_t>::max( ) ) ++value->draw_order;
							} else {
								value->flags &= ~detail::primitive_draw_last;
								if ( value->draw_order > std::numeric_limits<std::int32_t>::min( ) ) --value->draw_order;
							}
							( void )memory::safe_write( primitive, *value );
						}
					}
				}
			}
		}
		void generate( std::uintptr_t descriptor, std::uintptr_t object, std::uintptr_t args, std::uintptr_t output )
		{
			const auto original = reinterpret_cast<generate_fn>( hooks[ 0 ]->original( ) );
			const auto fallback = [&] { original( descriptor, object, args, output ); };
			if ( is_history_object( object ) ) return;
			const auto generation = revision.load( std::memory_order_acquire );
			const auto mask = enabled.load( std::memory_order_relaxed );
			if ( !attached.load( std::memory_order_acquire ) || !mask || generation & 1 ) { fallback( ); return; }
			const auto handle = memory::safe_read<std::uint32_t>( object + linux_chams_data::owner_offset ).value_or( 0xffffffff );
			if ( !handle || handle >= 0xfffffffe ) { fallback( ); return; }
			const auto runtime_client_module = item_client_module.load( std::memory_order_acquire );
			if ( !runtime_client_module ) { fallback( ); return; }
			const auto entities_opt = velocity::game::runtime_entities( );
			if ( !entities_opt ) { fallback( ); return; }
			const auto& entities = *entities_opt;
			const auto owner = entities.by_handle( handle );
			const auto view_handle = viewer.load( std::memory_order_relaxed );
			const auto view = entities.by_handle( view_handle );
			if ( !owner || !view ) { fallback( ); return; }
			const auto table = memory::safe_read<std::uintptr_t>( owner->object ).value_or( 0 );
			int target = -1;
			const auto player = velocity::game::current_player_bindings( );
			if ( player && table == player->pawn_vtable )
			{
				const auto team = memory::safe_read<std::uint8_t>( owner->object + player->team );
				const auto health = memory::safe_read<int>( owner->object + player->health );
				if ( team && health )
				{
					target = handle == view_handle ? int( chams_target::local ) : ( !team_mode.load( std::memory_order_relaxed ) || *team != view_team.load( std::memory_order_relaxed ) ) ? int( chams_target::enemy ) : int( chams_target::team );
					if ( *health <= 0 ) target += 3;
				}
			}
			else if ( table == arms_table.load(std::memory_order_acquire) ) target = int( chams_target::arms );
			else if ( table == weapon_table.load(std::memory_order_acquire) ) target = int( chams_target::weapon );
			else if ( player && ( mask & ( 1u << int( chams_target::weapon ) ) ) )
			{
				// World weapon entities are distinct from the first-person HUD model.
				// Restrict this path to a live weapon owned by the viewed pawn.
				static const auto owner_offset=systems::schemas::try_lookup("C_BaseEntity",fnv1a::runtime_hash("m_hOwnerEntity"));
				static const auto type_offset=systems::schemas::try_lookup("CCSWeaponBaseVData",fnv1a::runtime_hash("m_WeaponType"));
				const auto weapon_class=item::runtime_chams_group(owner->object,*runtime_client_module);
				const auto entity_owner=weapon_class && owner_offset ? memory::safe_read<std::uint32_t>(owner->object+*owner_offset) : std::nullopt;
				const auto data=entity_owner && *entity_owner==view_handle ? memory::safe_read<std::uintptr_t>(owner->object+player->vdata).value_or(0) : 0;
				const auto kind=data && type_offset ? memory::safe_read<std::uint32_t>(data+*type_offset) : std::nullopt;
				if (kind && (*kind<=cstypes::weapon_type::lmg || *kind==cstypes::weapon_type::taser)) target=int(chams_target::weapon);
			}
			if ( target < 0 && mask & ( ( ( 1u << ( int( chams_target::item_utility ) + 1 ) ) - 1 ) &
								  ~( ( 1u << int( chams_target::item_pistol ) ) - 1 ) ) )
			{
				if ( const auto group = item::runtime_dropped_chams_group( owner->object, *runtime_client_module ) ) target = int( chams_target::item_pistol ) + int( *group );
			}
			const auto history_mask = ( 1u << int( chams_target::backtrack ) ) | ( 1u << int( chams_target::onshot ) );
			if ( ( target == int( chams_target::enemy ) || target == int( chams_target::enemy_ragdoll ) ) && ( mask & history_mask ) )
			{
				capture_history_source( handle, owner->object, object, player );
				draw_history( handle, owner->object, object, mask, original, descriptor, args, output );
			}
			if ( target < 0 || !( mask & ( 1u << target ) ) ) { fallback( ); return; }
			chams_config config;
			config.enabled = true;
			std::array<std::uintptr_t, 3> layer_materials{ };
			std::uint32_t available = 0;
			for ( unsigned i = 0; i < 3; ++i )
			{
				const auto word = layers[ target ][ i ].load( std::memory_order_relaxed );
				auto& layer = config.layers[ i ];
				layer = { bool( word & 1 ), int( ( word >> 1 ) & 31 ), std::uint32_t( word >> 8 ) };
				if ( layer.enabled && layer.material < k_cham_material_slots )
				{
					layer_materials[ i ] = systems::materials::find_colored( layer.material, layer.color );
					if ( layer_materials[ i ] ) available |= 1u << layer.material;
				}
			}
			const auto current_entities = velocity::game::runtime_entities( );
			const auto current = current_entities ? current_entities->by_handle( handle ) : std::nullopt;
			std::atomic_thread_fence( std::memory_order_acquire );
			if ( revision.load( std::memory_order_acquire ) != generation || !current || current->object != owner->object || current->identity != owner->identity ) { fallback( ); return; }
			if ( target >= int( chams_target::item_pistol ) && item::runtime_dropped_chams_group( owner->object, *runtime_client_module ) != unsigned( target - int( chams_target::item_pistol ) ) ) { fallback( ); return; }
			// Like the original, styled scene objects stay outside PVS until the engine recreates them.
			if ( ( target < int( chams_target::arms ) || target >= int( chams_target::item_pistol ) ) && available )
			{
				( void )disable_scene_pvs( object );
			}
			for ( const int pass : plan_chams( config, available ) )
			{
				if ( pass == -2 ) break;
				if ( pass == -1 ) { fallback( ); continue; }
				const auto before = detail::read_primitive_buffer( output );
				if ( !before ) { fallback( ); return; }
				fallback( );
				const auto after = detail::read_primitive_buffer( output );
				if ( !after || after->count( ) < before->count( ) ) return;
				const auto& layer = config.layers[ pass ];
				const auto prim_col = 0x00ffffffu | ( layer.color & 0xff000000u );
				for ( int i = before->count( ); i < after->count( ); ++i ) ( void )detail::replace_primitive( after->at( i ), layer_materials[ pass ], prim_col, target==int(chams_target::local) );
			}
		}
		void sort_primitives( std::uintptr_t layer, std::uintptr_t entries, unsigned count )
		{
			reinterpret_cast<void ( * )( std::uintptr_t, std::uintptr_t, unsigned )>( sort_original.load( std::memory_order_acquire ) )( layer, entries, count );
			const auto generation = revision.load( std::memory_order_acquire );
			const auto mask = enabled.load( std::memory_order_relaxed );
			if ( !mask || generation & 1 || !entries || count < 2 || count > ( 1u << 20 ) ) return;
			std::array<detail::primitive_style, int( chams_target::count ) * 3> styles;
			unsigned style_count = 0;
			for ( unsigned t = 0; t < layers.size( ); ++t )
			{
				if ( !( mask & ( 1u << t ) ) ) continue;
				for ( unsigned i = 0; i < 3; ++i )
				{
					const auto word = layers[ t ][ i ].load( std::memory_order_relaxed );
					const int mat_id = int( ( word >> 1 ) & 31 );
					const auto col = std::uint32_t( word >> 8 );
					const auto material = systems::materials::find_colored( mat_id, col );
					const auto prim_col = 0x00ffffffu | ( col & 0xff000000u );
					if ( ( word & 1 ) && material ) styles[ style_count++ ] = { material, prim_col, is_additive_cham( mat_id ) ? 3 : i == 1 ? 1 : i == 0 ? 2 : 3, t==unsigned(chams_target::local) };
				}
			}
			std::atomic_thread_fence( std::memory_order_acquire );
			if ( !style_count || revision.load( std::memory_order_acquire ) != generation ) return;
			try
			{
				std::vector<detail::mesh_primitive> primitives( count );
				if ( !memory::copy_read( entries, primitives.data( ), primitives.size( ) * sizeof( primitives[ 0 ] ) ) ) return;
				const auto backtrack = backtrack_addresses.load( std::memory_order_acquire );
				if ( detail::sort_chams( primitives, std::span( styles.data( ), style_count ), backtrack.get( ) ) )
					( void )memory::copy_write( entries, primitives.data( ), primitives.size( ) * sizeof( primitives[ 0 ] ) );
			}
			catch ( const std::exception& error )
			{
				static std::atomic_flag noted;
				if ( !noted.test_and_set( ) ) std::fprintf( stderr, "[velocity] chams sort skipped: %s\n", error.what( ) );
			}
		}
	}
	void update_history_scene( )
	{
		static std::unordered_map<std::uint32_t, std::pair<onshot_pose, clock::time_point>> shots;
		const auto mask = enabled.load( std::memory_order_acquire );
		const auto history_mask = ( 1u << int( chams_target::backtrack ) ) | ( 1u << int( chams_target::onshot ) );
		if ( !( mask & history_mask ) && !history_object_count.load( std::memory_order_acquire ) )
		{
			shots.clear( );
			while ( pending_onshot_pose.take( ) ) { }
			return;
		}
		// History is captured on command ticks; updating native ghosts every
		// high-FPS render frame only repeats the same work and takes locks.
		static auto next_update = clock::time_point{};
		const auto update_time = clock::now( );
		if ( update_time < next_update ) return;
		next_update = update_time + std::chrono::milliseconds( 15 );
		static auto mesh = memory::find_module( "libmeshsystem.so" );
		static auto scene = memory::find_module( "libscenesystem.so" );
		if ( !mesh ) mesh = memory::find_module( "libmeshsystem.so" );
		if ( !scene ) scene = memory::find_module( "libscenesystem.so" );
		const auto player = velocity::game::current_player_bindings( );
		const auto entities = velocity::game::runtime_entities( );
		const auto transform_offset = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_nodeToWorld" ) );
		if ( !mesh || !scene ) return;
		struct native_history_binding { std::uintptr_t mesh_system{}, scene_system{}, scene_object{}, create{}, destroy{}; };
		static std::optional<native_history_binding> binding;
		static auto binding_retry = clock::time_point{};
		if ( !binding )
		{
			if ( update_time < binding_retry ) return;
			binding_retry = update_time + std::chrono::seconds( 1 );
			const auto mesh_table = memory::find_vtable_by_rtti( mesh->base, "CMeshSystem" );
			const auto scene_table = memory::find_vtable_by_rtti( scene->base, "CSceneSystem" );
			const auto object_table = memory::find_vtable_by_rtti( scene->base, "CSceneAnimatableObject" );
			const auto mesh_object = memory::get_module_interface( "libmeshsystem.so:MeshSystem001" );
						const auto create = memory::resolve_in_module( *mesh, "55 48 89 e5 41 57 41 56 41 55 49 89 f5 48 89 ce 4c 89 c9 41 54 49 89 d4 4c 89 c2 4c 89 ef 53 48 81 ec b8 00 00 00 4c 8b 45 10" );
			const auto destroy = memory::resolve_in_module( *scene, "55 48 8d 05 ? ? ? ? 48 89 e5 41 56 41 55 41 54 53 48 83 ec 30 f3 0f 7e 05 ? ? ? ? 66 48 0f 3a 22 c0 01 0f 29 45 b0 48 85 f6" );
			const auto global_lea = destroy ? destroy + 0x187 : 0;
			const auto lea_code = global_lea ? memory::safe_read<std::array<std::uint8_t, 3>>( global_lea ) : std::nullopt;
			const auto displacement = global_lea ? memory::safe_read<std::int32_t>( global_lea + 3 ) : std::nullopt;
			const auto storage = lea_code == std::array<std::uint8_t, 3>{ 0x48, 0x8d, 0x1d } && displacement ? global_lea + 7 + *displacement : 0;
			const bool writable_storage = storage && std::any_of( scene->segments.begin( ), scene->segments.end( ), [&]( const auto& seg ) { return seg.writable && storage >= seg.begin && storage + 8 <= seg.end; } );
			const auto scene_object = writable_storage ? memory::safe_read<std::uintptr_t>( storage ).value_or( 0 ) : 0;
			const auto matrices = memory::resolve_in_module( *scene, "4c 8b a6 c8 00 00 00" );
			const auto count = memory::resolve_in_module( *scene, "44 8b be c0 00 00 00" );
			const auto group = memory::resolve_in_module( *scene, "49 89 87 a8 00 00 00" );
			if ( !mesh_table || !scene_table || !object_table || !mesh_object || !scene_object || !create || !destroy || !matrices || !count || !group || count != matrices + 0x1c ||
				 memory::safe_read<std::uintptr_t>( mesh_object ) != mesh_table || memory::safe_read<std::uintptr_t>( scene_object ) != scene_table ||
				 memory::safe_read<std::uintptr_t>( mesh_table + 19 * 8 ) != create || memory::safe_read<std::uintptr_t>( scene_table + 16 * 8 ) != destroy ) return;
			binding = native_history_binding{ mesh_object, scene_object, object_table, create, destroy };
			history_object_vtable.store( object_table, std::memory_order_release );
		}
		const auto mesh_system = binding->mesh_system;
		const auto scene_system = binding->scene_system;
		const auto object_table = binding->scene_object;

		{
			std::lock_guard lock( history_mutex );
			const auto removed = std::erase_if( history_retired, [ & ]( const auto& entry ) {
				return memory::safe_read<std::uintptr_t>( entry.object ) != object_table ||
					memory::safe_read<std::uintptr_t>( entry.object + 0xa8 ) != entry.group ||
					memory::safe_read<std::uintptr_t>( entry.object + 0x100 ) != entry.node + 0x138 ||
					memory::safe_read<std::uint32_t>( entry.object + linux_chams_data::owner_offset ) != 0xffffffff;
			} );
			if ( removed ) { publish_history_addresses( ); history_object_count.fetch_sub( unsigned( removed ), std::memory_order_release ); }
		}
		using destroy_fn = void ( * )( std::uintptr_t, std::uintptr_t );
		const auto create = reinterpret_cast<mesh_create_fn>( binding->create );
		const auto destroy = reinterpret_cast<destroy_fn>( binding->destroy );
		const auto retire_native = [ & ]( std::uint32_t handle, const history_object& entry ) {
			// Drawing holds only this target's lock; never hold the shared history
			// lock while the scene system waits for renderer workers.
			{
				// The entry has already been removed from history_objects, so no
				// new draw can acquire it after this in-flight draw finishes.
				std::lock_guard draw_lock( history_draw_mutex[ handle % history_draw_mutex.size( ) ] );
			}
			const auto flags = memory::safe_read<std::uint64_t>( entry.object + 0x70 );
			if ( flags && !( *flags & ( 1ull << 62 ) ) &&
				 memory::safe_read<std::uintptr_t>( entry.object ) == object_table &&
				 memory::safe_read<std::uintptr_t>( entry.object + 0xa8 ) == entry.group &&
				 memory::safe_read<std::uintptr_t>( entry.object + 0x100 ) == entry.node + 0x138 &&
				 memory::safe_read<std::uint32_t>( entry.object + linux_chams_data::owner_offset ) == 0xffffffff )
			{
				destroy( scene_system, entry.object );
				return true;
			}
			return false;
		};
		if ( !( mask & history_mask ) || !player || !entities || !transform_offset )
		{
			std::vector<std::pair<std::uint32_t, history_object>> retired;
			{
				std::lock_guard lock( history_mutex );
				for ( auto& kind : history_objects )
				{
					for ( auto& [handle, entry] : kind ) { retired.emplace_back( handle, entry ); history_retired.push_back( entry ); }
					kind.clear( );
				}
				history_sources.clear( );
			}
			for ( const auto& [handle, entry] : retired ) ( void )retire_native( handle, entry );
			shots.clear( );
			while ( pending_onshot_pose.take( ) ) { }
			return;
		}
		const auto now = clock::now( );
		std::unordered_map<std::uint32_t, history_source> sources;
		{
			std::lock_guard lock( history_mutex );
			std::erase_if( history_sources, [ & ]( const auto& e ) { return now - e.second.seen > std::chrono::seconds( 2 ); } );
			sources = history_sources;
		}
		const auto source_valid = [ & ]( std::uint32_t handle, const history_source& source ) {
			const auto entity = entities->by_handle( handle );
			return entity && entity->object == source.pawn && memory::safe_read<std::uintptr_t>( source.pawn + player->scene ) == source.node &&
				memory::safe_read<std::uint32_t>( source.object + linux_chams_data::owner_offset ) == handle &&
				memory::safe_read<std::uintptr_t>( source.object + 0xa8 ) == source.group &&
				memory::safe_read<std::uintptr_t>( source.object + 0x100 ) == source.callback;
		};
		auto poses = pending_backtrack_poses.snapshot( );
		while ( auto shot = pending_onshot_pose.take( ) ) shots[ shot->handle ] = { std::move( *shot ), now };
		const bool backtrack_enabled = mask & ( 1u << int( chams_target::backtrack ) );
		const bool onshot_enabled = mask & ( 1u << int( chams_target::onshot ) );
		if ( !onshot_enabled ) shots.clear( );
		std::erase_if( shots, [ & ]( const auto& e ) { return now - e.second.second > std::chrono::seconds( 1 ); } );
		struct wanted_pose { std::uint32_t handle; std::uintptr_t pawn; int count; const std::array<history_matrix, 128>* matrices; math::vector3 origin; };
		std::array<std::vector<wanted_pose>, 2> wanted;
		const auto local = velocity::game::latest_local_player( );
		if ( backtrack_enabled && local && local->current_time ) for ( const auto& pose : poses )
			if ( visual_history_time_valid( pose.simulation_time, *local->current_time, features::combat::automatic_history_ms( ) ) )
				wanted[ 0 ].push_back( { pose.handle, pose.pawn, pose.count, &pose.matrices, pose.origin } );
		if ( onshot_enabled ) for ( const auto& [handle, shot] : shots ) wanted[ 1 ].push_back( { handle, shot.first.pawn, shot.first.count, &shot.first.matrices, {} } );
		for ( unsigned kind = 0; kind < wanted.size( ); ++kind ) for ( const auto& pose : wanted[ kind ] )
		{
			const auto source_it = sources.find( pose.handle );
			if ( source_it == sources.end( ) || source_it->second.pawn != pose.pawn || now - source_it->second.seen > std::chrono::milliseconds( 500 ) ||
				 !source_valid( pose.handle, source_it->second ) || pose.count <= 0 || pose.count > 128 ) { continue; }
			const auto& source = source_it->second;
			if ( !kind )
			{
				const auto origin = memory::safe_read<math::vector3>( source.node + player->origin );
				if ( !origin || !visual_backtrack_separated( *origin, pose.origin ) )
				{
					// Stop drawing an existing ghost immediately, but retain it briefly
					// so movement can resume without rebuilding a scene object.
					std::lock_guard lock( history_mutex );
					const auto existing = history_objects[0].find( pose.handle );
					if ( existing != history_objects[0].end( ) && existing->second.expires > now ) existing->second.expires = now;
					continue;
				}
				const auto bone_ptr = memory::safe_read<std::uintptr_t>( source.node + player->bones.cache ).value_or( 0 );
				const auto bone = memory::safe_read<velocity::game::bone_data>( bone_ptr );
				if ( !bone ) { continue; }
				const auto dx = bone->position.x - ( *pose.matrices )[ 0 ][ 3 ];
				const auto dy = bone->position.y - ( *pose.matrices )[ 0 ][ 7 ];
				const auto dz = bone->position.z - ( *pose.matrices )[ 0 ][ 11 ];
				const auto distance_sqr = dx * dx + dy * dy + dz * dz;
				// Reject stale records across teleports and respawns; they are not a
				// plausible short history of the current pawn.
				if ( !std::isfinite( distance_sqr ) || distance_sqr > 128.f * 128.f ) { continue; }
			}
			bool exists = false;
			{
				std::lock_guard lock( history_mutex );
				const auto it = history_objects[ kind ].find( pose.handle );
				if ( it != history_objects[ kind ].end( ) && it->second.pawn == pose.pawn && it->second.node == source.node &&
					 it->second.model == source.model && it->second.group == source.group )
				{
					it->second.matrices = *pose.matrices; it->second.count = pose.count;
					if ( !kind ) it->second.expires = now + std::chrono::milliseconds( 250 );
					else { it->second.started = now; it->second.expires = now + std::chrono::duration_cast<clock::duration>( std::chrono::duration<float>( onshot_fade.load( ) ) ); }
					exists = true;
				}
			}
			if ( !exists )
			{
				std::optional<history_object> old;
				{
					std::lock_guard lock( history_mutex );
					const auto it = history_objects[ kind ].find( pose.handle );
					if ( it != history_objects[ kind ].end( ) ) { old = it->second; history_retired.push_back( it->second ); history_objects[ kind ].erase( it ); }
				}
				if ( old ) ( void )retire_native( pose.handle, *old );
				alignas( 16 ) std::array<float, 8> transform{ };
				if ( !memory::copy_read( source.node + *transform_offset, transform.data( ), sizeof( transform ) ) ||
					 !std::all_of( transform.begin( ), transform.end( ), []( float x ) { return std::isfinite( x ); } ) ) continue;
				const auto object = create( mesh_system, source.model, transform.data( ), "AnimatableSceneObjectDesc", 0x2000000008ull, 0x4100000001ull, source.group );
				if ( !object ) continue;
				const auto count = memory::safe_read<int>( object + 0xc0 ).value_or( 0 );
				const auto matrix_ptr = memory::safe_read<std::uintptr_t>( object + 0xc8 ).value_or( 0 );
				const bool valid_object = memory::safe_read<std::uintptr_t>( object ) == object_table &&
					memory::safe_read<std::uintptr_t>( object + 0xa8 ) == source.group;
				if ( !valid_object || count <= 0 || count > pose.count || !matrix_ptr || !memory::safe_write( object + 0x100, source.callback ) )
				{
					if ( valid_object ) destroy( scene_system, object );
					continue;
				}
				history_object entry;
				entry.object = object; entry.pawn = pose.pawn; entry.node = source.node; entry.model = source.model; entry.group = source.group;
				entry.matrices = *pose.matrices; entry.count = pose.count; entry.started = now;
				entry.expires = now + ( kind ? std::chrono::duration_cast<clock::duration>( std::chrono::duration<float>( onshot_fade.load( ) ) ) : std::chrono::milliseconds( 250 ) );
				{
					std::lock_guard lock( history_mutex );
					history_objects[ kind ].emplace( pose.handle, std::move( entry ) );
					publish_history_addresses( );
					history_object_count.fetch_add( 1, std::memory_order_release );
				}
			}
			if ( kind ) shots.erase( pose.handle );
		}
		std::vector<std::pair<std::uint32_t, history_object>> retired;
		{
			std::lock_guard lock( history_mutex );
			for ( auto& [handle, entry] : history_objects[ 0 ] )
				if ( std::none_of( wanted[ 0 ].begin( ), wanted[ 0 ].end( ), [ & ]( const auto& pose ) { return pose.handle == handle && pose.pawn == entry.pawn; } ) )
					entry.expires = std::min( entry.expires, now );
			for ( unsigned kind = 0; kind < history_objects.size( ); ++kind )
				for ( auto it = history_objects[ kind ].begin( ); it != history_objects[ kind ].end( ); )
				{
					const bool keep = kind ? onshot_enabled && now < it->second.expires :
						backtrack_enabled && now < it->second.expires + std::chrono::seconds( 1 );
					if ( keep ) { ++it; continue; }
					retired.emplace_back( it->first, it->second ); history_retired.push_back( it->second ); it = history_objects[ kind ].erase( it );
				}
		}
		for ( const auto& [handle, entry] : retired ) ( void )retire_native( handle, entry );
	}
	void update_chams( const chams_options& options )
	{
		static chams_options previous;
		if ( options != previous )
		{
			revision.fetch_add( 1, std::memory_order_acq_rel );
			unsigned mask = 0;
			for ( unsigned t = 0; t < options.targets.size( ); ++t )
			{
				const auto& config = options.targets[ t ];
				if ( options.pawn && config.enabled ) mask |= 1u << t;
				for ( unsigned i = 0; i < 3; ++i )
				{
					const auto& layer = config.layers[ i ];
					const bool valid = layer.material >= 0 && layer.material < k_cham_material_slots;
					const int base_mat = valid ? ( layer.material % 10 ) : 0;
					// Metallic (chrome) is an opaque surface; partial primitive alpha
					// can cause dither artifacts in the engine's opaque pass.
					const bool opaque_pbr = ( base_mat == 1 );
					const auto color = opaque_pbr ? ( layer.color | 0xff000000u ) : layer.color;
					layers[ t ][ i ].store( ( std::uint64_t( color ) << 8 ) | ( std::uint64_t( valid ? layer.material : 0 ) << 1 ) | ( layer.enabled && valid ), std::memory_order_relaxed );
				}
			}
			enabled.store( mask, std::memory_order_relaxed );
			viewer.store( options.pawn, std::memory_order_relaxed );
			view_team.store( options.team, std::memory_order_relaxed );
			team_mode.store( options.team_mode, std::memory_order_relaxed );
			onshot_fade.store( std::clamp( options.onshot_fade, .1f, 5.f ), std::memory_order_relaxed );
			revision.fetch_add( 1, std::memory_order_release );
			previous = options;
		}
		if ( enabled.load( std::memory_order_acquire ) ) systems::materials::request( );
		if ( attached.load( std::memory_order_acquire ) ) return;
		if ( !enabled.load( std::memory_order_acquire ) ) return;
		static auto retry = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry ) return;
		retry = now + std::chrono::seconds( 1 );
		const auto scene = memory::find_module( "libscenesystem.so" );
		const auto client_module = memory::find_module( "libclient.so" );
		const auto base = client_module ? client_module->base : 0;
		if (!base || !scene || !client_module) return;
		const auto animated = memory::find_vtable_by_rtti(scene->base,"CAnimatableSceneObjectDesc");
		const auto basic = memory::find_vtable_by_rtti(scene->base,"CBaseSceneObjectDesc");
		const auto arms = memory::find_vtable_by_rtti(base,"C_CS2HudModelArms");
		const auto weapon = memory::find_vtable_by_rtti(base,"C_CS2HudModelWeapon");
		const auto generate_target = memory::resolve_in_module(*scene,"55 49 89 f3 48 89 e5 41 57 41 56 41 55 41 54 49 89 d4 53 48 81 ec ? ? ? ?");
		const auto sort_target = memory::resolve_in_module(*scene,"55 48 89 e5 41 57 49 89 f7 89 d6 41 56 41 55 41 54 53 48 89 fb 48 81 ec ? ? ? ?");
		const auto sort_a = memory::resolve_in_module(*scene,"49 8b 76 18 89 ca 4c 89 ff e8 ? ? ? ?");
		const auto sort_b = memory::resolve_in_module(*scene,"44 89 ca 4c 89 c6 4c 89 ff 4c 89 85 ? ? ? ? e8 ? ? ? ?");
		const auto owner_check = memory::resolve_in_module(*scene,"b8 ff ff ff ff 48 89 87 b0 00 00 00");
		const auto pvs_check = memory::resolve_in_module(*scene,"49 8b 86 90 00 00 00 48 85 c0 74 12 48 8b bd 88 fe ff ff 41 f6 46 68 08 0f 85 ? ? ? ?");
		const auto primitive_check = memory::resolve_in_module(*scene,"8b 46 0c 3b 46 08 0f 8d ? ? ? ? 83 c0 01 48 8b 16 89 46 0c 48 98 48 6b c0 70 4c 8d 74 02");
		const auto call_target = [](std::uintptr_t site) -> std::uintptr_t {
			const auto op = memory::safe_read<std::uint8_t>(site); const auto rel = memory::safe_read<std::int32_t>(site+1);
			return op && *op==0xe8 && rel ? std::uintptr_t(std::intptr_t(site+5)+*rel) : 0;
		};
		if (!animated || !basic || !arms || !weapon || !generate_target || !sort_target || !sort_a || !sort_b ||
			!owner_check || !pvs_check || !primitive_check || primitive_check < generate_target || primitive_check-generate_target>0x1800 ||
			memory::safe_read<std::uintptr_t>(animated+4*8)!=generate_target || memory::safe_read<std::uintptr_t>(basic+4*8)!=generate_target ||
			call_target(sort_a+9)!=sort_target || call_target(sort_b+16)!=sort_target) return;
		item_client_module.store( std::make_shared<const memory::module>( *client_module ), std::memory_order_release );
		client.store(base,std::memory_order_release); scene_base.store(scene->base,std::memory_order_release);
		arms_table.store(arms,std::memory_order_release); weapon_table.store(weapon,std::memory_order_release);
		const std::array tables{animated,basic};
		for (unsigned i=0;i<hooks.size();++i) {
			if (!hooks[i]->active() && !hooks[i]->install_readonly(*scene,tables[i]-scene->base+4*8,generate_target,reinterpret_cast<std::uintptr_t>(&generate))) return;
		}
		if (!hooks[0]->active() || !hooks[1]->active()) return;
		sort_original.store(sort_target,std::memory_order_release);
		const std::array calls{sort_a+9,sort_b+16};
		for (unsigned i=0;i<sort_hooks.size();++i) {
			if ((!sort_hooks[i]->bound() && !sort_hooks[i]->bind(*scene,calls[i]-scene->base,sort_target,reinterpret_cast<std::uintptr_t>(&sort_primitives))) ||
				(!sort_hooks[i]->enabled() && !sort_hooks[i]->set_enabled(true))) return;
		}
		attached.store( true, std::memory_order_release );
	}
}
