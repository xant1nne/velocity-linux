#include <core/systems/schemas.hpp>
#include <core/features/esp/glow.hpp>
#include <core/features/misc/dlight.hpp>
#include <core/features/misc/trajectory.hpp>
#include <core/features/esp/player/player.chams.hpp>
#include <core/features/esp/item/item.chams.hpp>
#include <fstream>
#include <core/features/world/world.hpp>
#include <core/features/world/scene.hpp>
#include <core/features/world/exposure.hpp>
#include <core/systems/visibility.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/features/combat/combat.hpp>
#include <core/features/combat/antiaim_state.hpp>
#include <pch/platform.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/features/esp/player/player.overlay.hpp>
#include <core/systems/equipment_icons.hpp>
#include <core/features/esp/other/other.overlay.hpp>
#include <core/features/esp/projectile/inferno.overlay.hpp>
#include <core/rendering/rendering.hpp>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <core/systems/convars.hpp>
#include <core/features/misc/removals.hpp>
#include <core/systems/commands.hpp>
#include <core/systems/events.hpp>
#include <core/systems/sound.hpp>
#include <core/systems/particles.hpp>
#include <utilities/logging/logging.hpp>
#include <core/features/misc/other.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/features/movement/movement_feedback.hpp>
#include <core/features/movement/movement_helper.hpp>
#include <core/features/misc/viewmodel.hpp>
#include <core/features/changer/skinchanger.hpp>
#include <core/systems/tracing.hpp>
#include <core/features/misc/camera.hpp>
#include <core/features/esp/other/bomb_prediction.hpp>
#include <SDL3/SDL.h>
#include <utilities/hooking/vtable.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/fnv1a.hpp>
namespace velocity::game {
	static_assert( linux_runtime_data::client_build_id == linux_visual_data::client_build_id &&
				   linux_schema_data::client_build_id == linux_visual_data::client_build_id );
	namespace {

		template <class T> T read( std::uintptr_t object, std::uint32_t offset )
		{
			return object && offset ? memory::safe_read<T>( object + offset ).value_or( T{ } ) : T{ };
		}
		constexpr auto scene = systems::schemas::lookup( "C_BaseEntity", "m_pGameSceneNode" ),
					   origin = systems::schemas::lookup( "CGameSceneNode", "m_vecAbsOrigin" ),
					   collision = systems::schemas::lookup( "C_BaseEntity", "m_pCollision" );
		constexpr auto weapon_services = systems::schemas::lookup( "C_BasePlayerPawn", "m_pWeaponServices" );
		static_assert( scene && origin && collision && weapon_services );
		std::vector<player_frame> frames;
		std::vector<spectator_frame> spectators;
		std::chrono::steady_clock::time_point next_spectator_capture{ };
		std::uint64_t spectator_context{ };
		int spectator_phase = -1;
		std::optional<bomb_frame> bomb;
		std::uint32_t bomb_handle = 0xffffffff;
		std::chrono::steady_clock::time_point next_bomb_scan{ };
		std::uint64_t bomb_scan_generation = 0;
		std::vector<item_frame> items;
		std::vector<projectile_frame> projectiles;
		std::vector<inferno_frame> infernos;
		std::vector<std::uint32_t> inferno_handles;
		std::vector<std::uint32_t> projectile_handles;
		std::chrono::steady_clock::time_point next_projectile_scan{ };
		bool projectile_esp_enabled( )
		{
			const auto& cfg = settings::g_esp.m_projectile.m_overlay;
			for ( unsigned group = 0; group < 6; group++ )
			{
				if ( cfg.is_active( group ) )
				{
					return true;
				}
			}
			return false;
		}
		std::vector<std::uint32_t> item_handles;
		std::chrono::steady_clock::time_point next_item_scan{ };
		bool item_esp_enabled( )
		{
			const auto& cfg = settings::g_esp.m_item.m_overlay;
			for ( unsigned group = 0; group < 6; group++ )
			{
				if ( cfg.is_active( group ) )
				{
					return true;
				}
			}
			return false;
		}

		bool finite( math::vector3 v )
		{
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) && v.length_sqr( ) < 1e12f;
		}
	} // namespace
	camera_frame::projection camera_frame::project_full( const math::vector3& p ) const
	{
		if ( !valid || !finite( p ) )
		{
			return { };
		}
		const auto w = matrix[ 3 ][ 0 ] * p.x + matrix[ 3 ][ 1 ] * p.y + matrix[ 3 ][ 2 ] * p.z + matrix[ 3 ][ 3 ];
		if ( !std::isfinite( w ) || std::abs( w ) < .001f )
		{
			return { };
		}
		const auto x = matrix[ 0 ][ 0 ] * p.x + matrix[ 0 ][ 1 ] * p.y + matrix[ 0 ][ 2 ] * p.z + matrix[ 0 ][ 3 ];
		const auto y = matrix[ 1 ][ 0 ] * p.x + matrix[ 1 ][ 1 ] * p.y + matrix[ 1 ][ 2 ] * p.z + matrix[ 1 ][ 3 ];
		const auto [ sw, sh ] = xdraw::viewport_size( );
		math::vector2 s{ sw * .5f * ( 1 + x / w ), sh * .5f * ( 1 - y / w ) };
		return {
			s, w, w > 0 && std::isfinite( s.x ) && std::isfinite( s.y ) && s.x >= 0 && s.x < sw && s.y >= 0 && s.y < sh
		};
	}
	math::vector2 camera_frame::project( const math::vector3& p ) const
	{
		auto v = project_full( p );
		return v.w > .001f ? v.screen : math::vector2{ NAN, NAN };
	}
	bounds_data project_bounds( const player_frame& p )
	{
		bounds_data result{ { INFINITY, INFINITY }, { -INFINITY, -INFINITY }, false };
		const auto [ sw, sh ] = xdraw::viewport_size( );
		for ( unsigned i = 0; i < 8; i++ )
		{
			auto v = visual_camera.project_full( p.origin + math::vector3{ i & 1 ? p.maxs.x : p.mins.x,
																		   i & 2 ? p.maxs.y : p.mins.y,
																		   i & 4 ? p.maxs.z : p.mins.z } );
			if ( v.w <= .001f || !camera_frame::projection_valid( v.screen ) )
			{
				continue;
			}
			const auto x = std::clamp( v.screen.x, -384.f, sw + 384.f ),
					   y = std::clamp( v.screen.y, -384.f, sh + 384.f );
			result.min.x = std::min( result.min.x, x );
			result.min.y = std::min( result.min.y, y );
			result.max.x = std::max( result.max.x, x );
			result.max.y = std::max( result.max.y, y );
			result.valid = true;
		}
		result.valid = result.valid && result.min.x < result.max.x && result.min.y < result.max.y;
		return result;
	}
	std::optional<item_frame> read_world_item( const entity_view& entities, const entity_record& entity,
											   std::uintptr_t base, const math::vector3& camera )
	{
		auto table = memory::safe_read<std::uintptr_t>( entity.object );
		if ( !table || *table < base )
		{
			return { };
		}
		const auto relative = *table - base;
		const auto& known = linux_visual_data::item_bindings;
		auto binding = std::lower_bound( known.begin( ), known.end( ), relative,
										 []( const auto& a, std::uintptr_t v ) { return a.vtable_rva < v; } );
		if ( binding == known.end( ) || binding->vtable_rva != relative )
		{
			return { };
		}
		const auto owner = memory::safe_read<std::uint32_t>(
			entity.object + systems::schemas::lookup( "C_BaseEntity", "m_hOwnerEntity" ) );
		if ( !owner || ( *owner && *owner != 0xffffffff ) )
		{
			return { };
		}
		const auto node = read<std::uintptr_t>( entity.object, scene );
		if ( !node || read<bool>( node, systems::schemas::lookup( "CGameSceneNode", "m_bDormant" ) ) )
		{
			return { };
		}
		const auto vdata_offset = current_player_bindings( )
			? current_player_bindings( )->vdata
			: ( systems::schemas::lookup( "C_BaseEntity", "m_nSubclassID" ) + 8 );
		const auto data = read<std::uintptr_t>( entity.object, vdata_offset );
		if ( !data )
		{
			return { };
		}
		item_frame item;
		item.handle = entity.handle;
		item.group = binding->group;
		item.origin = read<math::vector3>( node, origin );
		if ( !finite( item.origin ) )
		{
			return { };
		}
		item.name = memory::read_string(
			read<std::uintptr_t>( data, systems::schemas::lookup( "CCSWeaponBaseVData", "m_szName" ) ), 64 );
		if ( item.name.starts_with( "weapon_" ) )
		{
			item.name.erase( 0, 7 );
		}
		if ( item.name.empty( ) )
		{
			return { };
		}
		item.distance = camera.distance( item.origin ) * .01905f;
		auto still = entities.by_handle( entity.handle );
		if ( !still || still->object != entity.object )
		{
			return { };
		}
		if ( read<std::uint32_t>( entity.object, systems::schemas::lookup( "C_BaseEntity", "m_hOwnerEntity" ) ) !=
			 *owner )
		{
			return { };
		}
		return item;
	}
	void update_world_items( const entity_view& entities, std::uintptr_t base )
	{
		items.clear( );
		static auto module = memory::find_module( "libclient.so" );
		if ( !module || module->base != base ) return;
		const auto* layout = current_player_bindings( );
		if ( !layout ) return;
		if ( !item_esp_enabled( ) )
		{
			item_handles.clear( );
			next_item_scan = { };
			return;
		}
		const auto now = std::chrono::steady_clock::now( );
		const auto generation = entity_generation( );
		static std::uint64_t previous_generation = 0;
		if ( generation != previous_generation || now >= next_item_scan )
		{
			previous_generation = generation;
			next_item_scan = now + std::chrono::milliseconds( 64 );
			item_handles.clear( );
			for ( const auto& entity : entities.records( ) )
			{
				if ( features::esp::item::runtime_dropped_chams_group( entity.object, *module ) )
				{
					item_handles.push_back( entity.handle );
				}
			}
		}
		for ( auto handle : item_handles )
		{
			if ( auto entity = entities.by_handle( handle ) )
			{
				const auto group = features::esp::item::runtime_dropped_chams_group( entity->object, *module );
				const auto node = memory::safe_read<std::uintptr_t>( entity->object + layout->scene ).value_or( 0 );
				const auto data = memory::safe_read<std::uintptr_t>( entity->object + layout->vdata ).value_or( 0 );
				const auto origin = node ? memory::safe_read<math::vector3>( node + layout->origin ) : std::nullopt;
				const auto name = data ? memory::safe_read<std::uintptr_t>( data + layout->weapon_name ).value_or( 0 ) : 0;
				if ( !group || !origin || !finite( *origin ) || !name ) continue;
				item_frame item{ entity->handle, *group, *origin, visual_camera.origin.distance( *origin ) * .01905f, memory::read_string( name, 64 ) };
				if ( item.name.starts_with( "weapon_" ) ) item.name.erase( 0, 7 );
				const auto still = entities.by_handle( entity->handle );
				if ( !item.name.empty( ) && still && still->object == entity->object && still->identity == entity->identity ) items.push_back( std::move( item ) );
			}
		}
	}
	namespace {
	} // namespace
	void update_projectiles( const entity_view& entities, std::uintptr_t base )
	{
		projectiles.clear( );
		infernos.clear( );
		if ( !projectile_esp_enabled( ) )
		{
			reset_infernos( );
			inferno_handles.clear( );
			projectile_handles.clear( );
			next_projectile_scan = { };
			return;
		}
		const auto now = std::chrono::steady_clock::now( );
		const auto generation = entity_generation( );
		static std::uint64_t previous_generation = 0;
		if ( generation != previous_generation || now >= next_projectile_scan )
		{
			previous_generation = generation;
			next_projectile_scan = now + std::chrono::milliseconds( 16 );
			projectile_handles.clear( );
			inferno_handles.clear( );
			for ( const auto& entity : entities.records( ) )
			{
				const auto table = memory::safe_read<std::uintptr_t>( entity.object ).value_or( 0 );
				if ( table < base )
				{
					continue;
				}
				if ( table == base + linux_visual_data::inferno_vtable_rva )
				{
					inferno_handles.push_back( entity.handle );
					continue;
				}
				const auto& known = linux_visual_data::projectile_bindings;
				const auto b = std::lower_bound( known.begin( ), known.end( ), table - base,
												 []( const auto& a, std::uintptr_t v ) { return a.vtable_rva < v; } );
				if ( b != known.end( ) && b->vtable_rva == table - base )
				{
					projectile_handles.push_back( entity.handle );
				}
			}
		}
		if ( settings::g_esp.m_projectile.m_overlay.is_active( 5 ) )
		{
			for ( auto handle : inferno_handles )
			{
				if ( auto entity = entities.by_handle( handle ) )
				{
					if ( auto frame = read_inferno( entities, *entity, base ) )
					{
						infernos.push_back( std::move( *frame ) );
					}
				}
			}
		}
		for ( auto handle : projectile_handles )
		{
			if ( auto entity = entities.by_handle( handle ) )
			{
				if ( auto p = read_projectile( entities, *entity, base, visual_camera.origin ); p && !p->detonated )
				{
					projectiles.push_back( *p );
				}
			}
		}
	}
	void update_runtime_projectiles( const entity_view& entities )
	{
		projectiles.clear( );
		infernos.clear( );
		if ( !projectile_esp_enabled( ) ) { projectile_handles.clear( ); inferno_handles.clear( ); reset_infernos( ); next_projectile_scan = {}; return; }
		struct projectile_layout { std::array<std::uintptr_t, 5> tables{}; std::uint32_t scene{}, origin{}, dormant{}, explode{}, smoke_tick{}, smoke_active{}, decoy_tick{}; };
		static std::optional<projectile_layout> layout;
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now( );
		if ( !layout ) {
			if ( now < retry ) return;
			retry = now + std::chrono::seconds( 1 );
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return;
			projectile_layout candidate;
			constexpr std::array names{ "C_HEGrenadeProjectile", "C_FlashbangProjectile", "C_SmokeGrenadeProjectile", "C_MolotovProjectile", "C_DecoyProjectile" };
			for ( unsigned i = 0; i < names.size( ); ++i ) {
				candidate.tables[i] = memory::find_vtable_by_rtti( module->base, names[i] );
				if ( !candidate.tables[i] || std::find( candidate.tables.begin(), candidate.tables.begin()+i, candidate.tables[i] ) != candidate.tables.begin()+i ) return;
			}
			const auto schema = []( const char* owner, const char* name ) { return systems::schemas::try_lookup( owner, fnv1a::runtime_hash( name ) ); };
			const auto scene = schema("C_BaseEntity","m_pGameSceneNode"), origin = schema("CGameSceneNode","m_vecAbsOrigin"), dormant = schema("CGameSceneNode","m_bDormant"), explode = schema("C_BaseCSGrenadeProjectile","m_nExplodeEffectTickBegin"), smoke_tick = schema("C_SmokeGrenadeProjectile","m_nSmokeEffectTickBegin"), smoke_active = schema("C_SmokeGrenadeProjectile","m_bDidSmokeEffect"), decoy = schema("C_DecoyProjectile","m_nDecoyShotTick");
			if ( !scene || !origin || !dormant || !explode || !smoke_tick || !smoke_active || !decoy ) return;
			candidate.scene=*scene; candidate.origin=*origin; candidate.dormant=*dormant; candidate.explode=*explode; candidate.smoke_tick=*smoke_tick; candidate.smoke_active=*smoke_active; candidate.decoy_tick=*decoy;
			layout = candidate;
		}
		struct inferno_layout {
			std::uintptr_t table{ };
			std::uint32_t count{ }, burning{ }, life{ }, patches{ };
		};
		static std::optional<inferno_layout> fire_layout;
		static auto fire_retry = std::chrono::steady_clock::time_point{ };
		if ( !fire_layout && settings::g_esp.m_projectile.m_overlay.is_active( 5 ) && now >= fire_retry )
		{
			fire_retry = now + std::chrono::seconds( 1 );
			const auto module = memory::find_module( "libclient.so" );
			if ( module )
			{
				const auto table = memory::find_vtable_by_rtti( module->base, "C_Inferno" );
				const auto count = systems::schemas::try_lookup( "C_Inferno", fnv1a::runtime_hash( "m_drawableCount" ) );
				const auto burning = systems::schemas::try_lookup( "C_Inferno", fnv1a::runtime_hash( "m_bFireIsBurning" ) );
				const auto life = systems::schemas::try_lookup( "C_Inferno", fnv1a::runtime_hash( "m_nFireLifetime" ) );
				const auto anchor = memory::resolve_in_module( *module, "8b 87 ? ? ? ? 85 c0 0f 8e ? ? ? ? 55 48 8d 87 ? ? ? ?" );
				auto patch_code = *module;
				for ( auto& segment : patch_code.segments )
				{
					segment.begin = std::max( segment.begin, anchor );
					segment.end = std::min( segment.end, anchor + 0x200 );
				}
				const auto stride = anchor ? memory::resolve_in_module( patch_code, "49 81 c7 b0 01 00 00" ) : 0;
				const auto radius = anchor ? memory::resolve_in_module( patch_code, "f3 41 0f 10 97 a8 01 00 00" ) : 0;
				const auto radius_pair = memory::resolve_in_module( *module, "f3 41 0f 7e 85 a8 01 00 00" );
				const auto schema_class = systems::discover_schema_class( *module, "C_Inferno" );
				const auto code_count = anchor ? memory::safe_read<std::uint32_t>( anchor + 2 ) : std::nullopt;
				const auto patches = anchor ? memory::safe_read<std::uint32_t>( anchor + 18 ) : std::nullopt;
				constexpr std::uint32_t patch_bytes = 64 * 0x1b0;
				if ( table && count && burning && life && schema_class && code_count && *code_count == *count && patches &&
					 *patches <= schema_class->size && patch_bytes <= schema_class->size - *patches &&
					 *patches + patch_bytes == *count && stride && radius && radius_pair )
				{
					fire_layout = inferno_layout{ table, *count, *burning, *life, *patches };
				}
			}
		}
		const auto generation = entity_generation( );
		static std::uint64_t previous_generation{};
		if ( generation != previous_generation || now >= next_projectile_scan ) {
			previous_generation = generation; next_projectile_scan = now + std::chrono::milliseconds( 64 ); projectile_handles.clear( ); inferno_handles.clear( );
			for ( const auto& entity : entities.records( ) ) {
				const auto table = memory::safe_read<std::uintptr_t>( entity.object ).value_or( 0 );
				if ( fire_layout && table==fire_layout->table ) inferno_handles.push_back( entity.handle );
				if ( std::find( layout->tables.begin( ), layout->tables.end( ), table ) != layout->tables.end( ) ) projectile_handles.push_back( entity.handle );
			}
		}
		if ( fire_layout && settings::g_esp.m_projectile.m_overlay.is_active( 5 ) ) for (const auto handle : inferno_handles) {
			const auto entity=entities.by_handle(handle); if(!entity || memory::safe_read<std::uintptr_t>(entity->object)!=fire_layout->table) continue;
			const auto count=memory::safe_read<int>(entity->object+fire_layout->count);
			const auto life=memory::safe_read<float>(entity->object+fire_layout->life);
			const auto node=memory::safe_read<std::uintptr_t>(entity->object+layout->scene).value_or(0);
			if(!count || *count<0 || *count>64 || !life || !std::isfinite(*life) || *life<=0 || *life>120 || !node || memory::safe_read<std::uint8_t>(node+layout->dormant)!=0) continue;
			std::array<std::byte,64*0x1b0> raw{}; std::array<std::uint8_t,64> burning{};
			if (*count && (!memory::copy_read(entity->object+fire_layout->patches,raw.data(),*count*0x1b0) || !memory::copy_read(entity->object+fire_layout->burning,burning.data(),*count))) continue;
			inferno_frame result; result.handle=handle; result.count=*count; result.lifetime=*life; bool valid=true;
			for(int i=0;i<*count && valid;++i) {
				if(burning[i]>1) {valid=false;break;} auto& patch=result.patches[i]; patch.burning=burning[i]; if(!patch.burning) continue;
				const auto* bytes=raw.data()+i*0x1b0; std::memcpy(&patch.position,bytes,sizeof(patch.position)); std::memcpy(&patch.radius,bytes+0x1a8,4); std::memcpy(&patch.target_radius,bytes+0x1ac,4); std::memcpy(patch.traces.data(),bytes+0x38,sizeof(patch.traces));
				valid=finite(patch.position) && std::isfinite(patch.radius) && std::isfinite(patch.target_radius) && patch.radius>=0 && patch.radius<=2048 && patch.target_radius>=0 && patch.target_radius<=2048 && std::all_of(patch.traces.begin(),patch.traces.end(),[](float v){return std::isfinite(v) && v>=0 && v<=1.001f;});
			}
			const auto current=entities.by_handle(handle);
			if(valid && current && current->object==entity->object && current->identity==entity->identity && memory::safe_read<int>(entity->object+fire_layout->count)==count && memory::safe_read<std::uintptr_t>(entity->object+layout->scene)==node) infernos.push_back(std::move(result));
		}
		for ( const auto handle : projectile_handles ) {
			const auto entity = entities.by_handle( handle ); if ( !entity ) continue;
			const auto table = memory::safe_read<std::uintptr_t>( entity->object ).value_or( 0 );
			const auto found = std::find( layout->tables.begin( ), layout->tables.end( ), table ); if ( found == layout->tables.end( ) ) continue;
			const auto node = memory::safe_read<std::uintptr_t>( entity->object + layout->scene ).value_or( 0 );
			const auto dormant = node ? memory::safe_read<std::uint8_t>( node + layout->dormant ) : std::nullopt;
			const auto position = node ? memory::safe_read<math::vector3>( node + layout->origin ) : std::nullopt;
			if ( !dormant || *dormant || !position || !finite( *position ) ) continue;
			projectile_frame result{ handle, std::uint32_t( found - layout->tables.begin( ) ), *position, visual_camera.origin.distance( *position ) * .01905f };
			if ( result.group < 2 ) { const auto tick=memory::safe_read<int>(entity->object+layout->explode); if(!tick) continue; result.detonated=*tick>0; }
			else if ( result.group == 2 ) { const auto tick=memory::safe_read<int>(entity->object+layout->smoke_tick); const auto active=memory::safe_read<std::uint8_t>(entity->object+layout->smoke_active); if(!tick || !active || *active>1) continue; result.effect_tick=*tick; result.smoke_active=*active; }
			else if ( result.group == 4 ) { const auto tick=memory::safe_read<int>(entity->object+layout->decoy_tick); if(!tick) continue; result.effect_tick=*tick; }
			const auto current = entities.by_handle( handle );
			if ( !result.detonated && current && current->object == entity->object && current->identity == entity->identity && memory::safe_read<std::uintptr_t>( entity->object + layout->scene ) == node ) projectiles.push_back( result );
		}
	}
	void update_visuals( )
	{
				features::world::update_scene( );
		features::world::update_surface_settings( );
		features::world::update_fog( );
		features::world::exposure::update( );
		features::changer::update_runtime( );
		const auto& light = settings::g_misc.m_dlight;
		features::misc::update_dlight( { light.enabled.value, std::uint32_t( light.color.value ), light.radius.value, light.z_offset.value } );
		update_events( );
		systems::sound::update( );
		systems::particles::update( );
		features::esp::player::chams_options chams_options;
		const auto chams_local = latest_local_player( );
		if ( chams_local && chams_local->current_time )
		{
			chams_options.pawn = chams_local->view_pawn( );
			chams_options.team = chams_local->view_team;
			chams_options.team_mode = chams_local->team_mode;
		}
		features::esp::glow_options glow;
		glow.pawn = chams_options.pawn; glow.team = chams_options.team; glow.team_mode = chams_options.team_mode;
		glow.thirdperson = settings::g_misc.m_camera.thirdperson.value;
		const auto& player_glow = settings::g_esp.m_player.m_glow;
		const std::array glow_targets{ &player_glow.enemy, &player_glow.team, &player_glow.local, &player_glow.enemy_ragdoll, &player_glow.team_ragdoll, &player_glow.local_ragdoll };
		for ( unsigned i = 0; i < glow_targets.size( ); ++i ) glow.targets[ i ] = { glow_targets[ i ]->enabled.value, std::uint32_t( glow_targets[ i ]->color.value ) };
		const auto& item_glow = settings::g_esp.m_item.m_glow;
		for ( unsigned i = 0; i < item_glow.groups.size( ); ++i ) glow.targets[ 6 + i ] = { item_glow.is_active( i ), std::uint32_t( item_glow.groups[ i ].color.value ) };
		features::esp::update_glow( glow );
		const auto pack_chams_layer = []( const settings::esp::chams_layer& l ) -> features::esp::player::chams_layer {
			const int base = std::clamp( int( l.material.value ), 0, int( settings::esp::cham_ids::count ) - 1 );
			const int mat_slot = base + ( l.ignorez.value ? int( settings::esp::cham_ids::count ) : 0 );
			return { l.enabled.value, mat_slot, std::uint32_t( l.color.value ) };
		};
		const auto& chams = settings::g_esp.m_player.m_chams;
		const std::array<const settings::esp::chams_config*, 8> chams_configs{ &chams.enemy, &chams.team, &chams.local, &chams.enemy_ragdoll, &chams.team_ragdoll, &chams.local_ragdoll, &settings::g_esp.m_viewmodel.arms, &settings::g_esp.m_viewmodel.weapon };
		for ( unsigned t = 0; t < chams_configs.size( ); ++t )
		{
			const auto& source = *chams_configs[ t ];
			auto& target = chams_options.targets[ t ];
			target.enabled = source.enabled.value;
			const std::array layers{ &source.primary, &source.secondary, &source.overlay };
			for ( unsigned i = 0; i < layers.size( ); ++i ) target.layers[ i ] = pack_chams_layer( *layers[ i ] );
		}
		for ( const auto [target_id, source] : std::array{
			std::pair{ features::esp::player::chams_target::backtrack, &chams.backtrack },
			std::pair{ features::esp::player::chams_target::onshot, &chams.onshot } } )
		{
			auto& target = chams_options.targets[ int( target_id ) ];
			target.enabled = source->enabled.value;
			const std::array layers{ &source->primary, &source->secondary, &source->overlay };
			for ( unsigned i = 0; i < layers.size( ); ++i ) target.layers[ i ] = pack_chams_layer( *layers[ i ] );
		}
		chams_options.onshot_fade = chams.onshot_fade_time.value;
		const auto& item_chams = settings::g_esp.m_item.m_chams;
		for ( unsigned group = 0; group < item_chams.groups.size( ); ++group )
		{
			const auto& source = item_chams.groups[ group ];
			auto& target = chams_options.targets[ int( features::esp::player::chams_target::item_pistol ) + group ];
			target.enabled = item_chams.is_active( group );
			const std::array layers{ &source.primary, &source.secondary };
			for ( unsigned i = 0; i < layers.size( ); ++i ) target.layers[ i ] = pack_chams_layer( *layers[ i ] );
		}
		features::esp::player::update_chams( chams_options );

		const auto& weather_cfg = settings::g_world.m_weather;
		features::world::weather_options weather_options;
		weather_options.type = int( weather_cfg.type.value );
		weather_options.wind = weather_cfg.wind.value;
		weather_options.strength = weather_cfg.wind_strength.value;
		weather_options.direction = weather_cfg.wind_direction.value;
		weather_options.turbulence = weather_cfg.wind_turbulence.value;
		weather_options.color = { float( weather_cfg.color.value.r ), float( weather_cfg.color.value.g ),
								  float( weather_cfg.color.value.b ) };
		const auto weather_local = latest_local_player( );
		const auto weather_entities = runtime_entities( );
		const auto* weather_layout = current_player_bindings( );
		if ( weather_local && weather_entities && weather_layout && weather_local->current_time && weather_local->round_start )
		{
			weather_options.pawn = weather_local->view_pawn( );
			const auto pawn = weather_entities->by_handle( weather_options.pawn );
			const auto node = pawn && memory::safe_read<std::uintptr_t>( pawn->object ) == weather_layout->pawn_vtable ? memory::safe_read<std::uintptr_t>(
										 pawn->object + weather_layout->scene )
										 .value_or( 0 )
								   : 0;
			const auto origin = node ? memory::safe_read<math::vector3>(
										   node + weather_layout->origin )
									 : std::nullopt;
			if ( origin )
			{
				weather_options.origin = *origin;
				weather_options.time = *weather_local->current_time;
				weather_options.round_start = *weather_local->round_start;
				weather_options.enabled = weather_cfg.enabled.value;
			}
		}
		features::world::g_weather.update( weather_options );
		const auto& sound_cfg = settings::g_misc.m_impacts;
		if ( sound_cfg.hit_sound.value )
		{
			features::misc::impacts::prepare_sound( int( sound_cfg.hit_sound_type.value ), sound_cfg.custom_hit_sound.value );
		}
		if ( sound_cfg.death_sound.value )
		{
			features::misc::impacts::prepare_sound( int( sound_cfg.death_sound_type.value ), sound_cfg.custom_death_sound.value );
		}
		if ( sound_cfg.death_effect.value && sound_cfg.death_effect_style.value == 1 && !sound_cfg.mute_thunder.value )
		{
			features::misc::impacts::prepare_sound( int( settings::misc::impacts::sound_type::thunder ), { } );
		}
		const auto hit_local = latest_local_player( );
		features::misc::g_impacts.update(
			sound_cfg.hit_marker.value, sound_cfg.hit_effect.value,
			hit_local ? hit_local->team_mode : true, sound_cfg.hit_sound.value, sound_cfg.death_sound.value,
			sound_cfg.hit_log.value, sound_cfg.console_log.value, sound_cfg.chat_log.value,
			sound_cfg.bullet_impact_effect.value &&
				sound_cfg.bullet_impact_effect_type.value != settings::misc::impacts::bullet_impact_type::sparks,
			sound_cfg.bullet_impact_effect.value &&
				sound_cfg.bullet_impact_effect_type.value != settings::misc::impacts::bullet_impact_type::overlay,
			sound_cfg.bullet_tracers.value, sound_cfg.death_effect.value );
		logging::update_game_logs( settings::g_misc.disable_game_logs.value );
		const auto& autobuy = settings::g_misc.m_autobuy;
		features::misc::autobuy_options purchases{
			autobuy.enabled.value, autobuy.primary_weapon.value, autobuy.secondary_weapon.value,
			autobuy.armor.value,   autobuy.taser.value,			 autobuy.defuser.value
		};
		for ( std::size_t i = 0; i < purchases.grenades.size( ); ++i )
		{
			purchases.grenades[ i ] = autobuy.grenades[ i ];
		}
		const auto& buyer = latest_local_player( );
		const bool can_buy = buyer && buyer->alive( ) && buyer->team >= 2 && !buyer->in_cinematic;
		features::misc::other::update_autobuy( purchases, can_buy );
		features::misc::other::update_killfeed( settings::g_misc.preserve_killfeed.value, settings::g_misc.killfeed_auto_clear_round_end.value );
		const auto& name_changer = settings::g_misc.m_name_changer;
		features::misc::other::update_name_changer(
			{ name_changer.clantag.value, name_changer.override_name.value, name_changer.name.value,
			  name_changer.clantag_text.value, name_changer.clantag_anim.value, name_changer.clantag_speed.value,
			  name_changer.clantag_brackets.value } );
		update_command_input(
			{ .slowwalk_speed = settings::g_movement.slowwalk.value ? settings::g_movement.slowwalk_speed.value : 0.f,
			  .bunnyhop = settings::g_movement.bhop.value,
			  .fastladder = settings::g_movement.fastladder.value,
			  .edgejump = settings::g_movement.edgejump.value,
			  .edgestop = settings::g_movement.edgestop.value,
			  .jumpbug = settings::g_movement.jumpbug.value,
			  .edgebug = settings::g_movement.edgebug.value,
			  .edgebug_mode = settings::g_movement.edgebug_mode.value,
			  .edgebug_passes = settings::g_movement.edgebug_passes.value,
			  .edgebug_jump_steps = settings::g_movement.edgebug_include_jump_steps.value,
			  .airstrafe = settings::g_movement.airstrafe.value,
			  .fully_directional = settings::g_movement.airstrafe_fully_directional.value } );
		update_viewmodel( );
		update_camera( );
		update_removals( );
		bomb.reset( );
		std::uint64_t requested_bomb = 0;
		if ( settings::g_esp.m_other.bomb_timer.value )
		{
			const auto local = latest_local_player( );
			const auto* binding = current_bomb_binding( );
			const auto* player = current_player_bindings( );
			const auto entities = runtime_entities( );
			if ( local && local->current_time && binding && player && entities )
			{
				const auto owner = entities->by_handle( local->observer_handle ? local->observer_controller_handle : local->controller_handle );
				auto entity = entities->by_handle( bomb_handle );
				const auto now = std::chrono::steady_clock::now( );
				const auto generation = entity_generation( );
				if ( ( !entity || memory::safe_read<std::uintptr_t>( entity->object ) != binding->table ) &&
					 ( generation != bomb_scan_generation || now >= next_bomb_scan ) ) {
					bomb_handle = 0xffffffff; entity.reset(); bomb_scan_generation = generation;
					next_bomb_scan = now + std::chrono::seconds( 1 );
					for ( const auto& e : entities->records() ) if ( memory::safe_read<std::uintptr_t>( e.object ) == binding->table ) { entity=e; bomb_handle=e.handle; break; }
					 }
				const auto pawn = entities->by_handle( local->view_pawn() );
				if ( entity && owner && pawn && memory::safe_read<std::uintptr_t>(owner->object)==player->controller_vtable && memory::safe_read<std::uintptr_t>(pawn->object)==player->pawn_vtable && memory::safe_read<std::uint32_t>(owner->object+player->pawn_handle)==local->view_pawn() ) {
					const auto blow=memory::safe_read<float>(entity->object+binding->blow), length=memory::safe_read<float>(entity->object+binding->length);
					const auto exploded=memory::safe_read<std::uint8_t>(entity->object+binding->exploded), defused=memory::safe_read<std::uint8_t>(entity->object+binding->defused), defusing=memory::safe_read<std::uint8_t>(entity->object+binding->defusing);
					const auto site=memory::safe_read<int>(entity->object+binding->site);
					if ( blow && length && exploded && defused && defusing && site && std::isfinite(*blow) && std::isfinite(*length) && *blow>0 && *length>0 && *length<=1000 && *exploded<=1 && *defused==0 && *defusing<=1 && *site>=0 && *site<=1 ) {
						const auto remaining=*blow-*local->current_time; const bool exploding=*exploded || remaining<=0;
						const auto again=entities->by_handle(entity->handle);
						if ((!exploding || remaining>=-2.f) && remaining<=*length+1.f && again && again->object==entity->object && memory::safe_read<float>(entity->object+binding->blow)==blow) {
							bomb=bomb_frame{entity->handle,*site,remaining,*length,exploding,bool(*defusing)};
							requested_bomb=bomb_prediction_cache::key(bomb->handle,local->view_pawn());
							bomb->damage=latest_bomb_prediction(requested_bomb);
							bomb->health=read<int>(pawn->object,player->health);
						}
					}
				}
			}
			else
			{
				bomb_handle = 0xffffffff;
				next_bomb_scan = { };
			}
		}
		else
		{
			bomb_handle = 0xffffffff;
			next_bomb_scan = { };
		}
		request_bomb_prediction( requested_bomb );
		if ( settings::g_esp.m_other.spectator_list.value )
		{
			const auto local = latest_local_player( );
			const auto binding = current_player_bindings( );
			const auto entities = runtime_entities( );
			if ( local && binding && entities )
			{
				static const auto alive = systems::schemas::try_lookup( "CCSPlayerController", fnv1a::runtime_hash( "m_bPawnIsAlive" ) ).value_or( 0 );
				static const auto name = systems::schemas::try_lookup( "CCSPlayerController", fnv1a::runtime_hash( "m_sSanitizedPlayerName" ) ).value_or( 0 );
				static const auto steam = systems::schemas::try_lookup( "CBasePlayerController", fnv1a::runtime_hash( "m_steamID" ) ).value_or( 0 );
				static const auto observer_pawn = systems::schemas::try_lookup( "CCSPlayerController", fnv1a::runtime_hash( "m_hObserverPawn" ) ).value_or( 0 );
				static const auto observer_services = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pObserverServices" ) ).value_or( 0 );
				static const auto observer_target = systems::schemas::try_lookup( "CPlayer_ObserverServices", fnv1a::runtime_hash( "m_hObserverTarget" ) ).value_or( 0 );
				const spectator_layout layout{ binding->controller_vtable,
											   binding->pawn_vtable,
											   binding->pawn_handle,
											   observer_pawn, observer_services, observer_target,
											   alive,
											   name,
											   steam };
				const auto context = ( std::uint64_t( local->controller_handle ) << 32 ) | local->view_pawn( );
				const auto now = std::chrono::steady_clock::now( );
				if ( context != spectator_context || local->game_phase != spectator_phase ||
					 now >= next_spectator_capture )
				{
					spectators = alive && name && steam && observer_pawn && observer_services && observer_target
						? read_spectators( *entities, layout, *local ) : std::vector<spectator_frame>{};
					spectator_context = context;
					spectator_phase = local->game_phase;
					next_spectator_capture = now + std::chrono::milliseconds( 16 );
				}
			}
			else
			{
				spectators.clear( );
				spectator_context = 0;
				next_spectator_capture = { };
			}
		}
		else
		{
			spectators.clear( );
			spectator_context = 0;
			next_spectator_capture = { };
		}
		frames.clear( );
		items.clear( );
		projectiles.clear( );
		infernos.clear( );
		visual_camera.valid = false;
		struct reset_invalid_inferno {
			~reset_invalid_inferno( )
			{
				if ( !visual_camera.valid )
				{
					reset_infernos( );
				}
			}
		} reset_on_return;
		if ( !settings::g_esp.m_player.m_overlay[ 0 ].enabled.value &&
			 !settings::g_esp.m_player.m_overlay[ 1 ].enabled.value && !item_esp_enabled( ) &&
			 !projectile_esp_enabled( ) && !features::misc::g_impacts.active( true ) &&
			 !settings::g_misc.m_projectile_trajectory.enabled.value &&
			 !settings::g_combat.m_quickpeek.enabled.value &&
			 !settings::g_combat.m_penetration_crosshair.enabled.value &&
			 !settings::g_world.m_weather.enabled.value &&
			 !settings::g_movement.m_player_trail.enabled.value &&
			 !features::movement::feedback::has_active_visuals( ) &&
			 !features::movement::helper::has_active_segments( ) &&
			 !settings::g_misc.m_post_process.motion_blur.enabled.value &&
			 !settings::g_misc.m_post_process.m_chromatic_aberration.enabled.value )
		{
			return;
		}
		const auto local = latest_local_player( );
		const auto projection = current_camera_projection( );
		if ( !local || !projection ) return;
		visual_camera.matrix = projection->matrix;
		visual_camera.origin = projection->origin;
		visual_camera.angles = projection->angles;
		visual_camera.local_origin = projection->local_origin;
		visual_camera.valid = true;
		update_trajectory( );
		static auto visual_client = memory::find_module( "libclient.so" );
		if ( !visual_client ) visual_client = memory::find_module( "libclient.so" );
		if ( visual_client ) if ( const auto live = runtime_entities( ) ) update_world_items( *live, visual_client->base );
		if ( const auto live = runtime_entities( ) ) update_runtime_projectiles( *live );
		if ( !settings::g_esp.m_player.m_overlay[ 0 ].enabled.value &&
			 !settings::g_esp.m_player.m_overlay[ 1 ].enabled.value )
		{
			return;
		}
		const auto entities = runtime_entities( );
		const auto layout = current_player_bindings( );
		if ( !entities || !layout ) return;
		frames.reserve( 64 );
		const auto slots = entities->player_slots( );
		for ( const auto& controller : slots )
		{
			if ( !controller.object ) continue;
			auto frame = read_player_frame( *entities, controller, *layout );
			if ( !frame || frame->pawn == local->view_pawn( ) || frame->pawn == local->pawn_handle ) continue;
			frame->visible = player_visible( frame->controller, frame->pawn, local->view_pawn( ) );
			frames.push_back( std::move( *frame ) );
		}
		std::sort( frames.begin( ), frames.end( ), []( const auto& a, const auto& b ) {
			return ( a.origin - visual_camera.origin ).length_sqr( ) >
				   ( b.origin - visual_camera.origin ).length_sqr( );
		} );

	}
	const std::vector<player_frame>& player_frames( )
	{
		return frames;
	}
	bool visuals_active( )
	{
		return features::misc::g_impacts.active( ) || features::movement::feedback::has_active_visuals( ) ||
			   features::movement::helper::has_active_segments( ) ||
			   bomb.has_value( ) || !spectators.empty( ) || trajectory_active( ) ||
			   ( visual_camera.valid && ( settings::g_world.m_weather.enabled.value ||
										  settings::g_combat.m_quickpeek.enabled.value || settings::g_esp.m_player.m_overlay[ 0 ].enabled.value ||
										  settings::g_esp.m_player.m_overlay[ 1 ].enabled.value ||
										  item_esp_enabled( ) || projectile_esp_enabled( ) ) );
	}
	void overlay::on_render( xdraw::draw_list& list )
	{
		auto local = latest_local_player( );
		if ( !local || !visual_camera.valid )
		{
			reset( );
			return;
		}
		std::unordered_set<std::uintptr_t> current;
		for ( const auto& p : frames )
		{
			const auto& cfg = settings::g_esp.m_player.m_overlay[ local->other_team( p.team ) ? 0 : 1 ];
			if ( !cfg.enabled.value )
			{
				continue;
			}
			current.insert( p.controller );
			info v;
			v.controller = p.controller;
			v.pawn = p.pawn;
			v.health = p.health;
			v.team = p.team;
			v.money = p.money;
			v.armor = p.armor;
			v.ping = p.ping;
			v.distance = visual_camera.origin.distance( p.origin ) * .01905f;
			v.has_helmet = p.helmet;
			v.has_defuser = p.defuser;
			v.is_other_team = local->other_team( p.team );
			v.is_visible = p.visible;
			v.is_scoped = p.scoped;
			v.is_defusing = p.defusing;
			v.is_flashed = p.flashed;
			v.name = p.name;
			v.bones = p.bones;
			v.origin = p.origin;
			v.weapon.ptr = p.weapon.handle;
			v.weapon.vdata = p.weapon.handle;
			v.weapon.ammo = p.weapon.ammo;
			v.weapon.max_ammo = p.weapon.max_ammo;
			v.weapon.name = p.weapon.name;
			if ( cfg.m_oof_arrow.enabled.value )
			{
				add_oof_arrow( list, v, cfg.m_oof_arrow );
			}
			const auto bounds = project_bounds( p );
			if ( !bounds.valid )
			{
				continue;
			}
			draw_offsets offsets;
			if ( cfg.m_box.enabled.value )
			{
				add_box( list, bounds, cfg.m_box, v.is_visible );
			}
			if ( cfg.m_skeleton.enabled.value )
			{
				add_skeleton( list, v, cfg.m_skeleton, v.is_visible );
			}
			if ( cfg.m_health_bar.enabled.value )
			{
				add_health_bar( list, bounds, v, cfg.m_health_bar, offsets );
			}
			if ( cfg.m_ammo_bar.enabled.value && v.weapon.valid( ) )
			{
				add_ammo_bar( list, bounds, v, cfg.m_ammo_bar, offsets );
			}
			if ( cfg.m_name.enabled.value && !v.name.empty( ) )
			{
				add_name( list, bounds, v, cfg.m_name, offsets );
			}
			if ( cfg.m_weapon.enabled.value && !v.weapon.name.empty( ) )
			{
				add_weapon( list, bounds, v, cfg.m_weapon, offsets );
			}
			if ( cfg.m_info_flags.enabled.value )
			{
				add_flags( list, bounds, v, cfg.m_info_flags, offsets );
			}
		}
		std::erase_if( m_animations, [ & ]( const auto& item ) { return !current.contains( item.first ); } );
	}
	void draw_item_label( xdraw::draw_list& draw_list, const item_frame& info,
						  const settings::esp::item::overlay::group& cfg )
	{
		const auto screen = visual_camera.project( info.origin );
		if ( !visual_camera.projection_valid( screen ) )
		{
			return;
		}

		const auto show_icon = cfg.display == settings::esp::item::overlay::group::display_type::icon ||
							   cfg.display == settings::esp::item::overlay::group::display_type::text_and_icon;
		auto show_text = cfg.display == settings::esp::item::overlay::group::display_type::text ||
						 cfg.display == settings::esp::item::overlay::group::display_type::text_and_icon;
		auto y = screen.y;

		if ( show_icon )
		{
			const auto ico = equipment_icons.get( info.name, 0.35f );
			if ( ico && ico->texture )
			{
				const auto iw = static_cast<float>( ico->width );
				const auto ih = static_cast<float>( ico->height );
				const auto ix = std::floorf( screen.x - iw * 0.5f );
				const auto iy = std::floorf( y );

				constexpr auto outline{ xdraw::color{ 0, 0, 0, 255 } };

				draw_list.image( ix - 1.0f, iy, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix + 1.0f, iy, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix, iy - 1.0f, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix, iy + 1.0f, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix, iy, iw, ih, ico->texture.get( ), cfg.icon_color );

				y += ih + 1.0f;
			}
			else
			{

				show_text = true;
			}
		}

		if ( show_text )
		{
			xdraw::push_font( rendering::g_fonts.smallest_pixel7[ rendering::fonts::size::normal ] );

			const auto [ w, h ] = xdraw::measure_text( info.name );
			draw_list.text( std::floorf( screen.x - w * 0.5f ), std::floorf( y ), info.name, cfg.text_color,
							xdraw::text_style::outlined );

			xdraw::pop_font( );
		}
	}

	void draw_projectile_label( xdraw::draw_list& draw_list, const math::vector2& screen, const projectile_frame& info,
								const settings::esp::projectile::overlay::group& cfg )
	{
		static constexpr const char* k_names[]{ "he", "flash", "smoke", "molotov", "decoy" };
		static constexpr const char* k_hashes[]{ "hegrenade", "flashbang", "smokegrenade", "molotov", "decoy" };

		const auto show_icon = cfg.display == settings::esp::projectile::overlay::group::display_type::icon ||
							   cfg.display == settings::esp::projectile::overlay::group::display_type::text_and_icon;
		const auto show_text = cfg.display == settings::esp::projectile::overlay::group::display_type::text ||
							   cfg.display == settings::esp::projectile::overlay::group::display_type::text_and_icon;
		auto y = screen.y;

		if ( show_icon )
		{
			const auto ico = equipment_icons.get( k_hashes[ info.group ], 0.35f );
			if ( ico && ico->texture )
			{
				const auto iw = static_cast<float>( ico->width );
				const auto ih = static_cast<float>( ico->height );
				const auto ix = std::floorf( screen.x - iw * 0.5f );
				const auto iy = std::floorf( y - ih * 0.5f );

				constexpr auto outline{ xdraw::color{ 0, 0, 0, 255 } };

				draw_list.image( ix - 1.0f, iy, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix + 1.0f, iy, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix, iy - 1.0f, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix, iy + 1.0f, iw, ih, ico->texture.get( ), outline );
				draw_list.image( ix, iy, iw, ih, ico->texture.get( ), cfg.icon_color );

				y += ih * 0.5f + 1.0f;
			}
		}

		if ( show_text )
		{
			xdraw::push_font( rendering::g_fonts.smallest_pixel7[ rendering::fonts::size::normal ] );

			const auto name = k_names[ info.group ];
			const auto [ w, h ] = xdraw::measure_text( name );
			draw_list.text( std::floorf( screen.x - w * 0.5f ), std::floorf( y ), name, cfg.text_color,
							xdraw::text_style::outlined );

			xdraw::pop_font( );
		}
	}

	static void draw_antiaim_indicator(xdraw::draw_list& list)
	{
		const auto& cfg=settings::g_combat.m_antiaim;
		if (!cfg.enabled.value || !cfg.direction_indicator.value) return;
		const auto yaw=features::combat::antiaim_state::current();
		const auto local=latest_local_player(); const auto entities=runtime_entities(); const auto layout=current_player_bindings();
		if (!yaw || !local || !local->alive() || !entities || !layout) return;
		const auto pawn=entities->by_handle(local->pawn_handle);
		const auto node=pawn ? memory::safe_read<std::uintptr_t>(pawn->object+layout->scene).value_or(0) : 0;
		const auto origin=node ? memory::safe_read<math::vector3>(node+layout->origin) : std::nullopt;
		if (!origin) return;
		constexpr int segments=48;
		std::array<math::vector2,segments+1> points{};
		for (int i=0;i<=segments;++i) {
			const float degrees=*yaw-30.f+60.f*float(i)/segments;
			const float rad=degrees*0.017453292519943295f;
			const auto screen=visual_camera.project({origin->x+28.f*std::cos(rad),origin->y+28.f*std::sin(rad),origin->z-2.f});
			if (!visual_camera.projection_valid(screen)) return;
			points[i]=screen;
		}
		const auto color=cfg.direction_indicator_color.value;
		const auto fade=[](int i) { const float edge=1.f-std::fabs(float(i)/segments-.5f)*2.f; return edge*edge*edge*(edge*(edge*6.f-15.f)+10.f); };
		for (int i=0;i<segments;++i) {
			const auto f0=fade(i), f1=fade(i+1); const float points_xy[]{points[i].x,points[i].y,points[i+1].x,points[i+1].y};
			const xdraw::color colors[]{{color.r,color.g,color.b,std::uint8_t(float(color.a)*std::max(f0,.05f))},{color.r,color.g,color.b,std::uint8_t(float(color.a)*std::max(f1,.05f))}};
			const float thickness=3.f*((f0+f1)*.5f*.85f+.15f);
			if (cfg.direction_indicator_glow.value) {
				const auto strength=std::clamp(cfg.direction_indicator_glow_strength.value,0.f,1.f);
				const xdraw::color glow_colors[]{{color.r,color.g,color.b,std::uint8_t(float(colors[0].a)*strength)},{color.r,color.g,color.b,std::uint8_t(float(colors[1].a)*strength)}};
				xdraw::get_glow().polyline_gradient(points_xy,glow_colors,false,thickness+2.f);
			}
			list.polyline_gradient(points_xy,colors,false,thickness);
		}
		// Sleek 3D chevron arrow at the center of the AA direction arc
		{
			const float yaw_r = *yaw * 0.017453292519943295f;
			const float fwd_x = std::cos( yaw_r ), fwd_y = std::sin( yaw_r );
			const float rgt_x = -fwd_y, rgt_y = fwd_x;
			const auto tip = visual_camera.project( { origin->x + fwd_x * 38.f, origin->y + fwd_y * 38.f, origin->z - 1.5f } );
			const auto left_w = visual_camera.project( { origin->x + fwd_x * 29.f - rgt_x * 6.5f, origin->y + fwd_y * 29.f - rgt_y * 6.5f, origin->z - 1.5f } );
			const auto right_w = visual_camera.project( { origin->x + fwd_x * 29.f + rgt_x * 6.5f, origin->y + fwd_y * 29.f + rgt_y * 6.5f, origin->z - 1.5f } );
			if ( visual_camera.projection_valid( tip ) && visual_camera.projection_valid( left_w ) && visual_camera.projection_valid( right_w ) )
			{
				const float tri[ 6 ]{ tip.x, tip.y, left_w.x, left_w.y, right_w.x, right_w.y };
				if ( cfg.direction_indicator_glow.value )
				{
					const auto ga = static_cast<std::uint8_t>( color.a * std::clamp( cfg.direction_indicator_glow_strength.value, 0.f, 1.f ) * 0.85f );
					xdraw::get_glow( ).convex_filled( { tri, 6 }, color.alpha( ga ) );
				}
				list.convex_filled( { tri, 6 }, color.alpha( static_cast<std::uint8_t>( color.a * 0.88f ) ) );
				list.polyline( { tri, 6 }, xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( color.a * 0.75f ) }, true, 1.1f );
			}
		}
	}

	void draw_game_visuals( )
	{
		static overlay players;
		auto& list = xdraw::get( xdraw::layer::bottom );
		players.on_render( list );
		features::combat::g_rage.on_render( list );
		draw_antiaim_indicator( list );
		draw_trajectory( list );
		// 3D glowing player movement trail
		{
			const auto& tcfg = settings::g_movement.m_player_trail;
			struct trail_node {
				math::vector3 pos;
				double time;
			};
			static std::vector<trail_node> trail_nodes{};
			static std::uint32_t trail_pawn{ 0 };
			const auto lp = latest_local_player( );
			const auto& origin = visual_camera.local_origin;
			const bool origin_ok = std::isfinite( origin.x ) && std::isfinite( origin.y ) && std::isfinite( origin.z ) && origin.length_sqr( ) > 1.0f;
			if ( !tcfg.enabled.value || !lp || !lp->alive( ) || !origin_ok || !visual_camera.valid )
			{
				trail_nodes.clear( );
				trail_pawn = 0;
			}
			else
			{
				const double now = std::chrono::duration<double>( std::chrono::steady_clock::now( ).time_since_epoch( ) ).count( );
				const double dur = std::clamp<double>( tcfg.duration.value, 0.2, 5.0 );
				if ( trail_pawn != lp->pawn_handle ||
					 ( !trail_nodes.empty( ) && ( origin - trail_nodes.back( ).pos ).length( ) > 220.0f ) )
				{
					trail_nodes.clear( );
					trail_pawn = lp->pawn_handle;
				}
				const math::vector3 feet{ origin.x, origin.y, origin.z + 3.0f };
				if ( trail_nodes.empty( ) || ( feet - trail_nodes.back( ).pos ).length( ) >= 4.0f )
				{
					trail_nodes.push_back( { feet, now } );
					if ( trail_nodes.size( ) > 256 ) trail_nodes.erase( trail_nodes.begin( ) );
				}
				std::erase_if( trail_nodes, [ & ]( const trail_node& n ) { return now - n.time > dur; } );
				if ( trail_nodes.size( ) >= 2 )
				{
					auto& glow = xdraw::get_glow( );
					const auto c = tcfg.color.value;
					const float width = std::clamp( tcfg.width.value, 0.8f, 6.0f );
					for ( std::size_t i = 1; i < trail_nodes.size( ); ++i )
					{
						const float life = static_cast<float>( 1.0 - std::clamp( ( now - trail_nodes[ i ].time ) / dur, 0.0, 1.0 ) );
						const auto p0 = visual_camera.project( trail_nodes[ i - 1 ].pos );
						const auto p1 = visual_camera.project( trail_nodes[ i ].pos );
						if ( !camera_frame::projection_valid( p0 ) || !camera_frame::projection_valid( p1 ) ) continue;
						const float seg[ 4 ]{ p0.x, p0.y, p1.x, p1.y };
						const auto a = static_cast<std::uint8_t>( static_cast<float>( c.a ) * life * life );
						if ( a < 4 ) continue;
						glow.polyline( { seg, 4 }, xdraw::color{ c.r, c.g, c.b, static_cast<std::uint8_t>( a * 0.55f ) }, false, width * 2.6f );
						list.polyline( { seg, 4 }, xdraw::color{ c.r, c.g, c.b, a }, false, width );
						list.polyline( { seg, 4 }, xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( a * 0.65f ) }, false, std::max( 0.8f, width * 0.4f ) );
					}
				}
			}
		}
		// PixelSurf 3D white-line ledge edge & surfed segment visualization
		if ( settings::g_movement.pixel_surf_visual.value && visual_camera.valid )
		{
			const auto ps = features::movement::feedback::snapshot_ps_visuals( );
			auto& glow = xdraw::get_glow( );
			if ( ps.has_ledge )
			{
				const auto p0 = visual_camera.project( ps.ledge_a );
				const auto p1 = visual_camera.project( ps.ledge_b );
				if ( camera_frame::projection_valid( p0 ) && camera_frame::projection_valid( p1 ) )
				{
					const float seg[ 4 ]{ p0.x, p0.y, p1.x, p1.y };
					const std::uint8_t a = ps.surfing ? 255 : 210;
					glow.polyline( { seg, 4 }, xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( a * 0.45f ) }, false, 5.0f );
					list.polyline( { seg, 4 }, xdraw::color{ 255, 255, 255, a }, false, ps.surfing ? 2.4f : 1.8f );
				}
			}
			if ( ps.surf_trail.size( ) >= 2 )
			{
				const auto now = std::chrono::steady_clock::now( );
				const float rem = ps.surfing
					? 1.f
					: std::clamp( std::chrono::duration<float>( ps.trail_until - now ).count( ) / 3.5f, 0.f, 1.f );
				const auto base_a = static_cast<std::uint8_t>( 245.f * rem );
				if ( base_a > 4 )
				{
					for ( std::size_t i = 1; i < ps.surf_trail.size( ); ++i )
					{
						const auto p0 = visual_camera.project( ps.surf_trail[ i - 1 ] );
						const auto p1 = visual_camera.project( ps.surf_trail[ i ] );
						if ( !camera_frame::projection_valid( p0 ) || !camera_frame::projection_valid( p1 ) ) continue;
						const float seg[ 4 ]{ p0.x, p0.y, p1.x, p1.y };
						glow.polyline( { seg, 4 }, xdraw::color{ 255, 255, 255, static_cast<std::uint8_t>( base_a * 0.5f ) }, false, 5.5f );
						list.polyline( { seg, 4 }, xdraw::color{ 255, 255, 255, base_a }, false, 2.2f );
					}
				}
			}
		}
		// Real-time 3D Movement Helper (thin color-coded lines for PS / EB / HeadSurf / WallTech)
		if ( settings::g_movement.m_helper.enabled.value && visual_camera.valid )
		{
			const auto& hcfg = settings::g_movement.m_helper;
			const auto segs = features::movement::helper::snapshot_segments( );
			auto& glow = xdraw::get_glow( );
			auto* font = hcfg.show_labels.value ? xdraw::primary_font( ) : nullptr;
			const float width = std::clamp( hcfg.line_width.value, 0.8f, 3.0f );
			const float max_dist = std::clamp( hcfg.range.value, 140.f, 520.f ) + 100.f;
			for ( const auto& seg : segs )
			{
				const float dist = ( seg.center - visual_camera.local_origin ).length( );
				if ( dist > max_dist ) continue;
				const auto p0 = visual_camera.project( seg.a );
				const auto p1 = visual_camera.project( seg.b );
				if ( !camera_frame::projection_valid( p0 ) || !camera_frame::projection_valid( p1 ) ) continue;

				const float fade = std::clamp( 1.f - std::max( 0.f, dist - max_dist * 0.55f ) / ( max_dist * 0.45f ), 0.f, 1.f );
				const auto alpha = static_cast<std::uint8_t>( 215.f * fade );
				if ( alpha < 8 ) continue;

				xdraw::color col{ 255, 255, 255, alpha };
				const char* tag = "PS";
				switch ( seg.kind )
				{
				case features::movement::helper::spot_kind::pixelsurf:
					col = { 255, 255, 255, alpha }; tag = "PS"; break;
				case features::movement::helper::spot_kind::edgebug:
					col = { 120, 225, 255, alpha }; tag = "EB"; break;
				case features::movement::helper::spot_kind::headsurf:
					col = { 140, 245, 205, alpha }; tag = "HS"; break;
				case features::movement::helper::spot_kind::walltech:
					col = { 198, 164, 255, alpha }; tag = "WB"; break;
				}
				const float line[ 4 ]{ p0.x, p0.y, p1.x, p1.y };
				glow.polyline( { line, 4 }, xdraw::color{ col.r, col.g, col.b, static_cast<std::uint8_t>( alpha * 0.35f ) }, false, width * 2.4f );
				list.polyline( { line, 4 }, col, false, width );

				if ( font && dist < 190.f )
				{
					const auto pm = visual_camera.project( seg.center );
					if ( camera_frame::projection_valid( pm ) )
					{
						const auto [ tw, th ] = xdraw::measure_text( tag, font );
						list.text( pm.x - tw * 0.5f, pm.y - th - 2.f, tag, col, xdraw::text_style::shadowed, font );
					}
				}
			}
		}
		features::movement::feedback::draw_screen_effects( );
		features::world::g_weather.on_render( list );
		features::misc::g_impacts.on_render( list );
		features::misc::g_impacts.on_render_notifications( list );
		draw_other_visuals( list, spectators, bomb );
		if ( visual_camera.valid )
		{
			const auto& cfg = settings::g_esp.m_projectile.m_overlay;
			draw_infernos( list, xdraw::get( xdraw::layer::middle ), infernos );
			for ( const auto& p : projectiles )
			{
				if ( cfg.is_active( p.group ) && p.distance <= cfg.get_group( p.group ).max_distance )
				{
					const auto screen = visual_camera.project( p.origin );
					if ( !camera_frame::projection_valid( screen ) )
					{
						continue;
					}
					draw_projectile_label( xdraw::get( xdraw::layer::middle ), screen, p, cfg.get_group( p.group ) );
				}
			}
		}
		if ( visual_camera.valid )
		{
			const auto& cfg = settings::g_esp.m_item.m_overlay;
			for ( const auto& item : items )
			{
				if ( cfg.is_active( item.group ) && item.distance <= cfg.get_group( item.group ).max_distance )
				{
					draw_item_label( list, item, cfg.get_group( item.group ) );
				}
			}
		}
	}
} // namespace velocity::game
