#include <core/features/combat/legit.hpp>
#include <core/features/misc/other.hpp>
#include <core/systems/schemas.hpp>
#include <pch/platform.hpp>
#include <core/features/misc/camera.hpp>
#include <core/features/misc/thirdperson_logic.hpp>
#include <core/features/misc/duckpeek_camera.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/input_angles.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/view.hpp>
#include <core/systems/camera_discovery.hpp>
#include <core/systems/visibility.hpp>
#include <core/systems/materials.hpp>
#include <core/features/esp/other/bomb_prediction.hpp>
#include <core/features/esp/player/player.chams.hpp>
#include <core/features/combat/combat.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/hooking/vtable.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/debug_log.hpp>
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <memory>
#include <chrono>

namespace velocity::game {
	namespace {

		template <class T> T read( std::uintptr_t object, std::uint32_t offset )
		{
			return object && offset ? memory::safe_read<T>( object + offset ).value_or( T{ } ) : T{ };
		}
		std::atomic<std::uintptr_t> camera_object{};
		std::atomic<std::uintptr_t> duckpeek_viewmodel_pawn{};
		std::atomic<float> duckpeek_viewmodel_height{};
		camera_binding camera_native;
		struct camera_options {
			std::atomic<bool> fov{ }, scoped_override{ }, aspect{ }, alive{ }, scoped{ }, recoil{ }, thirdperson{ };
			std::atomic<float> distance{ 85.f }, hull{ 12.f };
			std::atomic<std::uint32_t> pawn{ 0xffffffff }, controller{ 0xffffffff }, viewer{ 0xffffffff };
			std::atomic<bool> visibility{ };
			std::atomic<float> zoom{ NAN };
			std::atomic<float> normal_fov{ 90 }, scoped_fov{ 90 }, ratio{ 1.7777778f };
		} camera_config;
		std::atomic<std::uintptr_t> setup_original{ };
		std::optional<math::vector3> local_input_angles( )
		{
			const auto entities = runtime_entities( );
			const auto local = latest_local_player( );
			const auto* layout = current_player_bindings( );
			const auto binding = current_input_angle_binding( );
			const auto handle = camera_config.pawn.load( std::memory_order_relaxed ), controller = camera_config.controller.load( std::memory_order_relaxed );
			if ( !entities || !local || !layout || !binding || local->pawn_handle != handle || local->controller_handle != controller || !local->alive() || local->team < 2 ) return {};
			const auto pawn = entities->by_handle( handle ), owner = entities->by_handle( controller );
			if ( !pawn || !owner || memory::safe_read<std::uintptr_t>(pawn->object) != layout->pawn_vtable || memory::safe_read<std::uintptr_t>(owner->object) != layout->controller_vtable || memory::safe_read<std::uint32_t>(owner->object+layout->pawn_handle) != handle ) return {};
			// The record selected by read_input_angles_object is the last command
			// sample. CViewRender runs after SDL has updated CCSGOInput, so using
			// that sample here can keep thirdperson at one angle and fight the
			// mouse. Camera orientation must come from the live fallback vector.
			const auto input = memory::safe_read<std::uintptr_t>( binding->storage );
			if ( !input || !*input || memory::safe_read<std::uintptr_t>( *input ) != binding->layout.vtable ) return {};
			const auto angles = memory::safe_read<math::vector3>( *input + binding->layout.fallback );
			if ( !angles || !std::isfinite( angles->x ) || !std::isfinite( angles->y ) || !std::isfinite( angles->z ) ||
				angles->length_sqr( ) > 1e12f ) return {};
			return angles;
		}
		void apply_recoil_removal( std::uintptr_t view )
		{
			if ( !camera_config.alive.load( std::memory_order_relaxed ) )
			{
				return;
			}
			bool enabled = camera_config.recoil.load( std::memory_order_relaxed );
			if ( !enabled )
			{
				return;
			}
			const auto input = local_input_angles( );
			if ( !input )
			{
				return;
			}
			const auto original = memory::safe_read<math::vector3>( view + camera_native.layout.angles );
			if ( !original )
			{
				return;
			}
						if ( enabled )
			{
				const std::optional<velocity::game::local_player> local = latest_local_player( );
				const math::vector3 correction = local ? features::combat::legit_recoil_camera( local->identity( ) ) : math::vector3{};
				const math::vector3 angles = *input + correction;
				static auto next_report = std::chrono::steady_clock::time_point{};
				const auto now = std::chrono::steady_clock::now();
				if (now >= next_report && std::isfinite(original->x) && std::isfinite(original->y) && std::isfinite(original->z)) {
					next_report = now + std::chrono::seconds(1);
					velocity::debug::log("[camera] recoil_view native=(%.3f,%.3f,%.3f) input=(%.3f,%.3f,%.3f) correction=(%.3f,%.3f,%.3f)",
						original->x,original->y,original->z,input->x,input->y,input->z,correction.x,correction.y,correction.z);
				}
				( void )memory::safe_write( view + camera_native.layout.angles, angles );
			}
		}

		struct thirdperson_plan { math::vector3 eye{}, position{}, angles{}; float distance{}, fraction{}; bool firstperson{}, hit{}; };
		std::optional<thirdperson_plan> plan_thirdperson( bool& requested, float duckpeek_delta )
		{
			requested = false;
			bool enabled=camera_config.thirdperson.load(std::memory_order_relaxed);
						if (!enabled) return {};
			requested = true;
			if (!camera_config.alive.load(std::memory_order_relaxed)) return {};
			if (!tracing_bound()) return {};
			const auto entities=runtime_entities();
			const auto pawn=entities ? entities->by_handle(camera_config.pawn.load(std::memory_order_relaxed)) : std::nullopt;
			const auto angles=local_input_angles(); auto eye=pawn ? read_eye_position(*pawn) : std::nullopt;
			if (!pawn || !angles || !eye) return {};
			eye->z += duckpeek_delta;
			const auto distance=camera_config.distance.load(std::memory_order_relaxed);
			const auto size=camera_config.hull.load(std::memory_order_relaxed);
			if (!std::isfinite(distance) || !std::isfinite(size) || distance<0.f || size<0.f) return {};
			math::vector3 forward{}; math::helpers::angle_vectors_left(*angles,&forward);
			const auto desired=*eye-forward*distance;
			const math::vector3 mins{-size,-size,-size}, maxs{size,size,size};
			const auto trace=trace_hull(*eye,desired,mins,maxs,pawn->object);
			if (!trace) return {};
			const auto resolved=features::misc::thirdperson_logic::resolve(*eye,desired,distance,trace->fraction,trace->hit,trace->all_solid);
			if (!resolved) return {};
			const float fraction=resolved->fraction, actual=resolved->distance;
			const bool firstperson=resolved->firstperson; const auto position=resolved->position;
						return thirdperson_plan{*eye,position,*angles,actual,fraction,firstperson,trace->hit};
		}
		float duckpeek_camera_delta()
		{
			duckpeek_viewmodel_pawn.store(0,std::memory_order_release);
			static features::misc::duckpeek_camera_tracker tracker;
			const auto local=latest_local_player(); const auto entities=runtime_entities();
			if (!local || !local->alive() || local->in_cinematic || !entities) { tracker.reset(); return 0.f; }
			const auto pawn=entities->by_handle(local->pawn_handle);
			const auto* binding=current_player_bindings();
			if (!pawn || !binding || memory::safe_read<std::uintptr_t>(pawn->object)!=binding->pawn_vtable) return 0.f;
			static std::optional<std::uint32_t> height_offset;
			static auto retry=std::chrono::steady_clock::time_point{};
			if (!height_offset) {
				const auto now=std::chrono::steady_clock::now();
				if (now<retry) return 0.f;
				retry=now+std::chrono::seconds(1);
				const auto module=memory::find_module("libclient.so");
				if (!module) return 0.f;
				const auto owner=systems::discover_schema_class(*module,"C_BaseModelEntity");
				const auto vector=systems::discover_schema_class(*module,"CNetworkViewOffsetVector");
				if (!owner || !vector || vector->size<sizeof(float)) return 0.f;
				const auto field=owner->fields.find(fnv1a::runtime_hash("m_vecViewOffset"));
				const auto z=vector->fields.find(fnv1a::runtime_hash("m_vecZ"));
				if (field==owner->fields.end() || z==vector->fields.end() || z->second>vector->size-sizeof(float) ||
					owner->size<vector->size || field->second>owner->size-vector->size) return 0.f;
				height_offset=field->second+z->second;
			}
			const auto height=memory::safe_read<float>(pawn->object+*height_offset);
			const auto delta=height ? tracker.update(local->pawn_handle,settings::g_combat.m_duckpeek.enabled.value,*height) : std::nullopt;
			if (!delta) return 0.f;
			duckpeek_viewmodel_height.store(*delta,std::memory_order_relaxed);
			duckpeek_viewmodel_pawn.store(pawn->object,std::memory_order_release);
			return *delta;
		}
		void camera_setup( std::uintptr_t object )
		{
			using Fn = void ( * )( std::uintptr_t );
			const auto original = setup_original.load( std::memory_order_acquire );
			if ( !original )
			{
				return;
			}
			static features::misc::thirdperson_logic::transient_plan_guard thirdperson_guard;
			static std::optional<thirdperson_plan> last_thirdperson;
			static std::uint32_t last_thirdperson_pawn = 0xffffffffu;
			static float last_thirdperson_duckpeek_delta{};
			const auto duckpeek_delta = duckpeek_camera_delta();
			bool thirdperson_requested{};
			auto thirdperson = plan_thirdperson( thirdperson_requested, duckpeek_delta );
			const auto pawn_handle = camera_config.pawn.load( std::memory_order_relaxed );
			const auto now = std::chrono::steady_clock::now();
			if (thirdperson) {
				if (set_camera_thirdperson(true,pawn_handle,thirdperson->angles,thirdperson->distance,thirdperson->firstperson)) { thirdperson_guard.record(pawn_handle,now); last_thirdperson=thirdperson; last_thirdperson_pawn=pawn_handle; last_thirdperson_duckpeek_delta=duckpeek_delta; }
				else thirdperson.reset();
			}
			if (!thirdperson) {
				if (thirdperson_guard.hold_once(thirdperson_requested,pawn_handle,now) && last_thirdperson &&
					set_camera_thirdperson(true,last_thirdperson_pawn,last_thirdperson->angles,last_thirdperson->distance,last_thirdperson->firstperson)) {
					thirdperson=last_thirdperson;
					thirdperson->eye.z+=duckpeek_delta-last_thirdperson_duckpeek_delta;
					thirdperson->position.z+=duckpeek_delta-last_thirdperson_duckpeek_delta;
					}
				else { last_thirdperson.reset(); (void)set_camera_thirdperson(false,pawn_handle,{}); }
			}
			reinterpret_cast<Fn>( original )( object );
			features::esp::player::update_history_scene( );
			const auto& layout = camera_native.layout;
			const auto view = object + layout.view;
			if ( settings::g_combat.m_ragebot.enabled.value &&
				 settings::g_combat.m_ragebot.get_group( features::combat::g_shared.ctx( ).weapon_type ).nospread_enabled( ) )
			{
				if ( auto angles = memory::safe_read<math::vector3>( view + layout.angles ); angles && angles->z != 0.f )
				{
					angles->z = 0.f;
					( void )memory::safe_write( view + layout.angles, *angles );
				}
			}
			apply_recoil_removal( view );
			if (thirdperson) {
					const auto native=memory::safe_read<math::vector3>(view+layout.origin);
					const float native_distance=native ? (*native-thirdperson->eye).length() : NAN;
					const bool override_position=native && features::misc::thirdperson_logic::needs_position_override(thirdperson->hit,thirdperson->firstperson,native_distance,thirdperson->distance);
					if (override_position || duckpeek_delta > 0.f) (void)memory::safe_write(view+layout.origin,thirdperson->position);
			}
			else if (duckpeek_delta > 0.f) {
				if (auto position=memory::safe_read<math::vector3>(view+layout.origin); position && std::isfinite(position->z)) {
					position->z+=duckpeek_delta;
					(void)memory::safe_write(view+layout.origin,*position);
				}
			}
			features::misc::other::on_frame_stage_notify( );
			update_bomb_prediction( );
			if ( camera_config.visibility.load( std::memory_order_relaxed ) )
			{
				if ( const auto position = memory::safe_read<math::vector3>( view + layout.origin ) )
					update_player_visibility( *position, camera_config.viewer.load( std::memory_order_relaxed ) );
			}
			const bool scoped = camera_config.scoped.load( std::memory_order_relaxed );
			const bool scoped_override = camera_config.scoped_override.load( std::memory_order_relaxed );
			const bool fov = camera_config.fov.load( std::memory_order_relaxed ) &&
							 camera_config.alive.load( std::memory_order_relaxed ) && ( !scoped || scoped_override );
			const bool aspect = camera_config.aspect.load( std::memory_order_relaxed );
			static bool applied_aspect = false;
			static std::uint8_t original_aspect_mask{};
			if ( !aspect && applied_aspect )
			{
				const auto flags = read<std::uint8_t>( view, layout.flags );
				( void )memory::safe_write( view + layout.flags, std::uint8_t( ( flags & ~layout.aspect_mask ) | original_aspect_mask ) );
				applied_aspect = false;
			}
			if ( !fov && !aspect )
			{
				return;
			}
			float selected = read<float>( view, layout.fov );
			if ( fov )
			{
				selected = scoped
							   ? camera_config.scoped_fov.load( std::memory_order_relaxed )
							   : camera_config.normal_fov.load( std::memory_order_relaxed );
			}
			if ( fov )
			{
				const auto ratio = camera_config.zoom.load( std::memory_order_relaxed ),
						   desired = ratio * selected / 90.f;
				const auto handle = camera_config.pawn.load( std::memory_order_relaxed ),
						   controller = camera_config.controller.load( std::memory_order_relaxed );
				if ( std::isfinite( desired ) && desired >= 0 )
				{
					const auto entities = runtime_entities();
					const auto local = latest_local_player();
					const auto* player = current_player_bindings();
					const auto adjust = systems::schemas::try_lookup("C_BasePlayerPawn", fnv1a::runtime_hash("m_flFOVSensitivityAdjust"));
					if (entities && local && player && adjust && local->controller_handle==controller && local->pawn_handle==handle && local->alive()) {
						const auto pawn=entities->by_handle(handle), owner=entities->by_handle(controller);
						if (pawn && owner && memory::safe_read<std::uintptr_t>(pawn->object)==player->pawn_vtable && memory::safe_read<std::uintptr_t>(owner->object)==player->controller_vtable && memory::safe_read<std::uint32_t>(owner->object+player->pawn_handle)==handle) {
							const auto current=memory::safe_read<float>(pawn->object+*adjust);
							if (current && (!std::isfinite(*current) || std::abs(*current-desired)>=.0001f)) (void)memory::safe_write(pawn->object+*adjust,desired);
						}
					}
				}
			}
			if ( aspect )
			{
				if ( !applied_aspect ) original_aspect_mask = read<std::uint8_t>( view, layout.flags ) & layout.aspect_mask;
				applied_aspect = true;
				const auto ratio = camera_config.ratio.load( std::memory_order_relaxed );
				selected = std::atan( std::tan( selected * std::numbers::pi_v<float> / 360.f ) * ratio * .75f ) *
						   360.f / std::numbers::pi_v<float>;
				( void )memory::safe_write( view + layout.aspect, ratio );
				const auto flags = read<std::uint8_t>( view, layout.flags );
				( void )memory::safe_write( view + layout.flags, std::uint8_t( flags | layout.aspect_mask ) );
			}
			if ( std::isfinite( selected ) && selected > 1 && selected < 179 )
			{
				( void )memory::safe_write( view + layout.fov, selected );
			}
		}
	} // namespace
	float duckpeek_viewmodel_delta(std::uintptr_t pawn)
	{
		if (!pawn || duckpeek_viewmodel_pawn.load(std::memory_order_acquire)!=pawn ||
			camera_config.thirdperson.load(std::memory_order_relaxed)) return 0.f;
		return duckpeek_viewmodel_height.load(std::memory_order_relaxed);
	}
	void poll_camera_bindings( )
	{
		if ( camera_object.load( std::memory_order_acquire ) ) return;
		static std::uintptr_t rejected_base{};
		static std::string rejected_build;
		const auto client = memory::find_module( "libclient.so" );
		if ( !client || ( client->base == rejected_base && client->build_id == rejected_build ) ) return;
		std::unique_ptr<void, int ( * )( void* )> hold( dlopen( client->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ), &dlclose );
		if ( !hold ) return;
		const auto retained = memory::find_module( client->path );
		if ( !retained || retained->base != client->base || retained->build_id != client->build_id ) return;
		const auto found = discover_camera_binding( *retained );
		if ( !found )
		{
			rejected_base = client->base; rejected_build = client->build_id;
			std::fprintf( stderr, "[velocity] native camera discovery rejected: constructor/method/view layout missing or ambiguous\n" );
			return;
		}
		camera_native = *found;
		( void )hold.release( );
		camera_object.store( found->object, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native CViewRender instance resolved through constructor/RTTI\n" );
		std::fprintf( stderr, "[velocity] native camera runtime binding: slot=%u/%u view=%x fov=%x aspect=%x flags=%x mask=%x\n", found->setup_slot, found->slots, found->layout.view, found->layout.fov, found->layout.aspect, found->layout.flags, found->layout.aspect_mask );
	}

	std::uintptr_t current_camera_object( ) { return camera_object.load( std::memory_order_acquire ); }
	std::optional<float> current_camera_fov( )
	{
		const auto object = current_camera_object( );
		if ( !object ) return {};
		const auto value = memory::safe_read<float>( object + camera_native.layout.view + camera_native.layout.fov );
		return value && std::isfinite( *value ) && *value > 1 && *value < 179 ? value : std::nullopt;
	}

	std::optional<camera_projection> current_camera_projection( )
	{
		const auto object = current_camera_object( );
		const auto local = latest_local_player( );
		const auto entities = runtime_entities( );
		if ( !object || !local || !entities ) return {};
		const auto pawn = entities->by_handle( local->view_pawn( ) );
		if ( !pawn ) return {};
		const auto node = memory::safe_read<std::uintptr_t>( pawn->object + camera_native.scene_node ).value_or( 0 );
		if ( !node ) return {};
		const auto matrix = memory::safe_read<math::matrix4x4>( camera_native.matrix );
		const auto& layout = camera_native.layout;
		const auto origin = memory::safe_read<math::vector3>( object + layout.view + layout.origin ), angles = memory::safe_read<math::vector3>( object + layout.view + layout.angles ), position = memory::safe_read<math::vector3>( node + camera_native.node_origin );
		if ( !matrix || !origin || !angles || !position ) return {};
		const auto finite = []( const math::vector3& v ) { return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) && v.length_sqr( ) < 1e12f; };
		if ( !finite( *origin ) || !finite( *angles ) || !finite( *position ) ) return {};
		for ( const auto& row : matrix->mat ) for ( const auto value : row ) if ( !std::isfinite( value ) ) return {};
		for ( const auto row : { 0u, 1u, 3u } )
		{
			const auto length = ( *matrix )[ row ][ 0 ] * ( *matrix )[ row ][ 0 ] + ( *matrix )[ row ][ 1 ] * ( *matrix )[ row ][ 1 ] + ( *matrix )[ row ][ 2 ] * ( *matrix )[ row ][ 2 ];
			if ( length < 1e-10f || length > 1e8f ) return {};
		}
		const auto current = entities->by_handle( pawn->handle );
		const auto after = memory::safe_read<math::matrix4x4>( camera_native.matrix );
		if ( !current || current->object != pawn->object || memory::safe_read<std::uintptr_t>( pawn->object + camera_native.scene_node ) != node || !after || std::memcmp( &*matrix, &*after, sizeof( *matrix ) ) ) return {};
		return camera_projection{ *matrix, *origin, *angles, *position };
	}
	void update_camera( )
	{
				const auto& cfg = settings::g_misc.m_camera;
		const auto local = latest_local_player( );
		camera_config.viewer.store( local ? local->view_pawn( ) : 0xffffffff, std::memory_order_relaxed );
		camera_config.visibility.store( settings::g_esp.m_player.m_overlay[ 0 ].enabled.value ||
											settings::g_esp.m_player.m_overlay[ 1 ].enabled.value,
										std::memory_order_relaxed );
		camera_config.thirdperson.store( cfg.thirdperson.value, std::memory_order_relaxed );
		camera_config.distance.store( std::clamp( cfg.thirdperson_distance.value, 35.f, 200.f ),
									  std::memory_order_relaxed );
		camera_config.hull.store( std::clamp( cfg.thirdperson_hull_size.value, 0.f, 20.f ), std::memory_order_relaxed );
		camera_config.recoil.store( settings::g_misc.m_removals.recoil.value, std::memory_order_relaxed );
		camera_config.fov.store( cfg.change_fov.value, std::memory_order_relaxed );
		camera_config.scoped_override.store( cfg.scoped_fov_override.value, std::memory_order_relaxed );
		camera_config.aspect.store( cfg.change_aspect_ratio.value, std::memory_order_relaxed );
		camera_config.normal_fov.store( std::clamp( cfg.fov.value, 1.f, 170.f ), std::memory_order_relaxed );
		camera_config.scoped_fov.store( std::clamp( cfg.scoped_fov.value, 1.f, 170.f ), std::memory_order_relaxed );
		camera_config.ratio.store( std::clamp( cfg.aspect_ratio.value, .25f, 8.f ), std::memory_order_relaxed );
		camera_config.pawn.store( local ? local->pawn_handle : 0xffffffff, std::memory_order_relaxed );
		camera_config.controller.store( local ? local->controller_handle : 0xffffffff, std::memory_order_relaxed );
		camera_config.zoom.store( latest_convars( ).zoom_sensitivity.value_or( NAN ), std::memory_order_relaxed );
		camera_config.alive.store( local && local->alive( ) && !local->in_cinematic && local->team >= 2,
								   std::memory_order_relaxed );
		camera_config.scoped.store( local && local->scoped, std::memory_order_relaxed );
		static auto* hook = new hooking::vtable;
		if ( hook->active( ) )
		{
			return;
		}

		const auto object = camera_object.load( std::memory_order_acquire );
		if ( !object || memory::safe_read<std::uintptr_t>( object ).value_or( 0 ) != camera_native.vtable )
		{
			return;
		}
		setup_original.store( camera_native.setup, std::memory_order_release );
		if ( hook->attach( object, camera_native.slots ) &&
			 hook->replace( camera_native.setup_slot, reinterpret_cast<std::uintptr_t>( &camera_setup ) ) )
		{
			std::fprintf( stderr, "[velocity] native CViewRender camera callback attached\n" );
		}
	}
} // namespace velocity::game
