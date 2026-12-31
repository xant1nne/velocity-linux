#include <core/features/changer/skinchanger.hpp>
#include <core/features/changer/agent_models.hpp>
#include <core/features/changer/custom_agent.hpp>
#include <core/features/changer/lobby.hpp>
#include <core/features/changer/econ_item_system.hpp>
#include <core/settings.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/hooking/vtable.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace features::changer {
	namespace {
		using velocity::game::combat_bindings_ready;
		using velocity::game::combat_offset;
		using velocity::game::entity_record;
		struct applied_state {
			std::uintptr_t object{};
			std::uintptr_t identity{};
			std::uint32_t handle{};
			std::int16_t original_definition{};
			int original_paint{};
			int original_seed{};
			int original_stattrak{};
			float original_wear{};
			int original_item_id_high{};
			std::uint32_t original_item_id_low{};
			std::uint64_t original_item_id{};
			std::uint8_t original_initialized{};
			std::uint8_t original_disallow_soc{};
			std::optional<std::uint64_t> original_mesh{};
			std::optional<std::uint32_t> original_subclass{};
			std::uintptr_t original_model{};
		};
		struct glove_state {
			struct attribute { bool present{}; float value{}; };
			std::uintptr_t pawn{};
			std::uintptr_t identity{};
			std::uint32_t handle{};
			std::int16_t original_definition{};
			int original_item_id_high{};
			int original_item_id_low{};
			std::uint8_t original_initialized{};
			std::uint8_t original_disallow_soc{};
			std::uint8_t original_reapply{};
			std::uint8_t original_changed{};
			std::int16_t applied_definition{};
			settings::changer::applied_skin applied_skin{};
			std::array<attribute, 3> original_attributes{};
			std::uint64_t original_item_id{};
			std::uint32_t original_account_id{};
			std::uint8_t original_restore_material{};
		};

		std::unordered_map<std::uintptr_t, applied_state> states;
		std::unordered_map<std::uintptr_t, glove_state> glove_states;
		std::chrono::steady_clock::time_point next_diagnostic{};
		std::mutex changer_mutex;
		struct knife_choice { std::int16_t definition{}; settings::changer::applied_skin skin{}; };
		std::optional<knife_choice> knife_snapshot;
		struct agent_choice { std::string ct, t; bool ct_pending{}, t_pending{}, ct_custom{}, t_custom{}; };
		agent_choice agent_snapshot;
		struct agent_state {
			std::uintptr_t pawn{}, identity{}, original_model{}, applied_model{};
			std::uint32_t handle{};
			int team{};
			std::string path;
			bool custom{}, reapply{};
			agent_models::lifetime life;
			std::chrono::steady_clock::time_point next_reapply{};
		};
		std::optional<agent_state> active_agent;
		std::atomic<std::uintptr_t> frame_original{};
		void frame_stage( std::uintptr_t self, int stage );
		void ensure_frame_hook();
		void diagnostic_once( const char* message );

		struct knife_model_binding {
			std::uintptr_t knife_table{}, subclass_update{}, model_set{}, model_info{}, model_lookup{};
			std::uint32_t subclass{}, scene{}, owner{}, model_state{}, model_handle{};
		};
		const knife_model_binding& knife_model( )
		{
			const auto discover = []() -> knife_model_binding {
				const auto client = memory::find_module( "libclient.so" );
				const auto host = memory::find_module( "libhost.so" );
				const auto subclass = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_nSubclassID" ) );
				const auto scene = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_pGameSceneNode" ) );
				const auto owner = systems::schemas::try_lookup( "CGameSceneNode", fnv1a::runtime_hash( "m_pOwner" ) );
				const auto model_state = systems::schemas::try_lookup( "CSkeletonInstance", fnv1a::runtime_hash( "m_modelState" ) );
				const auto model_handle = systems::schemas::try_lookup( "CModelState", fnv1a::runtime_hash( "m_hModel" ) );
				if ( !client || !host || !subclass || !scene || !owner || !model_state || !model_handle ) return {};
				const auto table = memory::find_vtable_by_rtti( client->base, "C_Knife" );
				const auto updates = memory::find_patterns( *client, "55 48 89 e5 41 57 49 89 ff 41 56 41 55 41 54 53 48 81 ec ? ? ? ? 48 8b 07 ff 90 ? ? ? ? 89 c3 41 8b 87 ? ? ? ? 85 c0" );
				const auto vdata_write = memory::find_patterns( *client, "49 89 87 ? ? ? ? 48 85 c0 75 ? 49 8b 07 4c 89 ff" );
				const auto sites = memory::find_patterns( *client, "48 8d 05 ? ? ? ? 48 89 de 48 8b 38 48 8b 07 ff 50 ? 4c 89 e7 48 89 c6 e8 ? ? ? ?" );
				if ( !table || updates.size() != 1 || vdata_write.size() != 1 || sites.size() != 1 ||
					memory::safe_read<std::uint32_t>( updates[0] + 37 ) != *subclass ||
					vdata_write[0] < updates[0] || vdata_write[0] - updates[0] > 1024 ||
					memory::safe_read<std::uint32_t>( vdata_write[0] + 3 ) != *subclass + 8 ) return {};
				const auto site = sites[0];
				const auto global_rel = memory::safe_read<std::int32_t>( site + 3 );
				const auto set_rel = memory::safe_read<std::int32_t>( site + 26 );
				if ( !global_rel || !set_rel ) return {};
				const auto manager = memory::safe_read<std::uintptr_t>( site + 7 + *global_rel ).value_or( 0 );
				const auto iface = memory::get_module_interface( "libhost.so:GameModelInfo001" );
				const auto table_ptr = manager ? memory::safe_read<std::uintptr_t>( manager ).value_or( 0 ) : 0;
				const auto slot = memory::safe_read<std::uint8_t>( site + 18 );
				if ( !slot || *slot % sizeof( std::uintptr_t ) || *slot >= 0x80 ) return {};
				const auto lookup = table_ptr ? memory::safe_read<std::uintptr_t>( table_ptr + *slot ).value_or( 0 ) : 0;
				const auto valid_code = [&]( std::uintptr_t address ) { return std::any_of( host->segments.begin(), host->segments.end(), [&]( const auto& segment ) { return segment.executable && address >= segment.begin && address < segment.end; } ); };
				const auto manager_table = memory::find_vtable_by_rtti( host->base, "CGameModelInfo" );
				if ( !manager || manager != iface || !manager_table || table_ptr != manager_table || !lookup || !valid_code( lookup ) ) return {};
				std::array<std::byte, 192> lookup_code{};
				if ( !memory::copy_read( lookup, lookup_code.data(), lookup_code.size() ) ||
					memory::resolve_in_bytes( lookup_code, "48 85 f6 74 ? 80 3e 00 75 ?", lookup ) != lookup ||
					!memory::resolve_in_bytes( lookup_code, "be 76 6d 64 6c 4c 89 e7 e8 ? ? ? ?", lookup ) ) return {};
				const auto set = site + 30 + *set_rel;
				const auto setters = memory::find_patterns( *client, "55 48 89 e5 41 57 41 56 49 89 f6 41 55 41 54 49 89 fc 53 48 83 ec 08 48 63 87 ? ? ? ? 48 8b 9f ? ? ? ?" );
				if ( setters.size() != 1 || setters[0] != set ) return {};
				const auto handle_check = memory::find_patterns( *client, "48 85 c0 74 ? 48 8b 80 ? ? ? ? 4c 39 f0 0f 84 ? ? ? ? 4c 89 f6 48 89 df" );
				if ( handle_check.size() != 1 || handle_check[0] < set || handle_check[0] - set > 256 || memory::safe_read<std::uint32_t>( handle_check[0] + 8 ) != *model_state + *model_handle ) return {};
				return { table, updates[0], set, manager, lookup, *subclass, *scene, *owner, *model_state, *model_handle };
			};
			static knife_model_binding binding{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !( binding.model_set ) ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); binding = discover(); }
			}
			return binding;
		}

		std::uint32_t knife_subclass_token( std::int16_t definition )
		{
			const auto text = std::to_string( definition );
			constexpr std::uint32_t multiplier = 0x5bd1e995;
			std::uint32_t hash = 0x31415926u ^ std::uint32_t( text.size() );
			std::size_t i{};
			for ( ; i + 4 <= text.size(); i += 4 ) {
				std::uint32_t k{};
				for ( unsigned n = 0; n < 4; ++n ) k |= std::uint32_t( std::uint8_t( text[i+n] ) ) << ( 8 * n );
				k *= multiplier; k ^= k >> 24; k *= multiplier; hash *= multiplier; hash ^= k;
			}
			const auto remaining = text.size() - i;
			if ( remaining >= 3 ) hash ^= std::uint32_t( std::uint8_t( text[i+2] ) ) << 16;
			if ( remaining >= 2 ) hash ^= std::uint32_t( std::uint8_t( text[i+1] ) ) << 8;
			if ( remaining >= 1 ) { hash ^= std::uint32_t( std::uint8_t( text[i] ) ); hash *= multiplier; }
			hash ^= hash >> 13; hash *= multiplier; hash ^= hash >> 15;
			return hash;
		}

		std::optional<std::pair<std::uintptr_t, std::uintptr_t>> knife_scene_model( std::uintptr_t weapon )
		{
			const auto& native = knife_model();
			if ( !native.knife_table || memory::safe_read<std::uintptr_t>( weapon ) != native.knife_table ) return {};
			const auto scene = memory::safe_read<std::uintptr_t>( weapon + native.scene ).value_or( 0 );
			if ( !scene || memory::safe_read<std::uintptr_t>( scene + native.owner ) != weapon ) return {};
			const auto model = memory::safe_read<std::uintptr_t>( scene + native.model_state + native.model_handle );
			if ( !model || !*model || !memory::safe_read<std::uintptr_t>( *model ).value_or( 0 ) ) return {};
			return std::pair{ scene, *model };
		}

		std::uintptr_t model_resource( const std::string& path )
		{
			const auto& native = knife_model();
			if ( !native.model_lookup || ( !path.starts_with( "weapons/" ) && !path.starts_with( "characters/" ) && !path.starts_with( "agents/" ) ) || !path.ends_with( ".vmdl" ) || path.find( ".." ) != std::string::npos ) return 0;
			// Resource handles belong to the current game resource system. A
			// readable old pointer may have been recycled after changing maps.
			const auto model = memory::call<std::uintptr_t>( native.model_lookup, native.model_info, path.c_str() );
			if ( !model || !memory::safe_read<std::uintptr_t>( model ).value_or( 0 ) ) return 0;
			return model;
		}

		std::uintptr_t custom_model_resource( const std::string& path )
		{
			struct resource_binding { std::uintptr_t system{}, precache{}, status{}, init{}, type{}, destroy{}; };
			const auto discover = []() -> resource_binding {
				const auto host = memory::find_module( "libhost.so" );
				const auto resources = memory::find_module( "libresourcesystem.so" );
				const auto system = memory::get_module_interface( "libresourcesystem.so:ResourceSystem013" );
				const auto table = resources ? memory::find_vtable_by_rtti( resources->base, "CResourceSystem" ) : 0;
				if ( !host || !resources || !system || !table || memory::safe_read<std::uintptr_t>( system ) != table ) return {};
				const auto hits = memory::find_patterns( *resources, "55 48 89 e5 41 56 41 55 49 89 d5 41 54 49 89 f4 53 48 89 fb 48 83 c4 80 48 8b 07 ff 90 ? ? ? ? 83 f8 03" );
				if ( hits.size() != 1 ) return {};
				const auto slot_bytes = memory::safe_read<std::uint32_t>( hits[0] + 29 );
				if ( !slot_bytes || *slot_bytes % sizeof( std::uintptr_t ) || *slot_bytes >= 1024 ) return {};
				const auto status = memory::safe_read<std::uintptr_t>( table + *slot_bytes ).value_or( 0 );
				const auto executable = []( const auto& module, std::uintptr_t address ) {
					return std::any_of( module.segments.begin(), module.segments.end(), [&]( const auto& s ) { return s.executable && address >= s.begin && address < s.end; } );
				};
				if ( !executable( *resources, status ) ) return {};
				unsigned matches{};
				for ( std::size_t i = 0; i < 128; ++i ) {
					const auto method = memory::safe_read<std::uintptr_t>( table + i * sizeof( std::uintptr_t ) ).value_or( 0 );
					if ( !executable( *resources, method ) ) break;
					matches += method == hits[0];
				}
				if ( matches != 1 ) return {};
				const auto lookup = knife_model().model_lookup;
				std::array<std::byte, 192> code{};
				if ( !lookup || !memory::copy_read( lookup, code.data(), code.size() ) ) return {};
				const auto ctor_call = memory::resolve_in_bytes( code, "e8 ? ? ? ? f7 85 ? ? ? ? ff ff ff 3f", lookup );
				const auto type_site = memory::resolve_in_bytes( code, "be 76 6d 64 6c 4c 89 e7 e8 ? ? ? ?", lookup );
				const auto dtor_site = memory::resolve_in_bytes( code, "4c 89 e7 31 f6 e8 ? ? ? ?", lookup );
				const auto target = []( std::uintptr_t call ) -> std::uintptr_t {
					const auto rel = call ? memory::safe_read<std::int32_t>( call + 1 ) : std::nullopt;
					return rel ? call + 5 + *rel : 0;
				};
				const auto init = target( ctor_call ), type = target( type_site ? type_site + 8 : 0 ), destroy = target( dtor_site ? dtor_site + 5 : 0 );
				if ( !executable( *host, init ) || !executable( *host, type ) || !executable( *host, destroy ) ) return {};
				return { system, hits[0], status, init, type, destroy };
			};
			static resource_binding binding;
			static auto next_discovery = std::chrono::steady_clock::time_point{};
			if ( !binding.precache ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= next_discovery ) { next_discovery = now + std::chrono::seconds( 2 ); binding = discover(); }
				if ( !binding.precache ) { diagnostic_once( "[agentchanger] custom resource loading binding unavailable" ); return 0; }
			}
			if ( path.size() >= 200 || !path.starts_with( "characters/models/" ) || !path.ends_with( ".vmdl" ) || path.find( ".." ) != std::string::npos ) return 0;
			static std::unordered_map<std::string, std::chrono::steady_clock::time_point> retry;
			const auto now = std::chrono::steady_clock::now();
			if ( const auto found = retry.find( path ); found != retry.end() && now < found->second ) return 0;
			struct resource_name { std::uint32_t length{}, capacity{ 0xc00000c8 }; std::array<std::byte, 200> storage{}; std::uintptr_t hash{}, type{}; };
			static_assert( sizeof( resource_name ) == 0xe0 );
			resource_name name;
			memory::call<void>( binding.init, &name, path.c_str() );
			const bool typed = memory::call<bool>( binding.type, &name, 0x6c646d76u );
			std::uintptr_t result{};
			if ( typed ) {
				if ( memory::call<int>( binding.status, binding.system, &name ) != 3 )
					( void )memory::call<std::uintptr_t>( binding.precache, binding.system, &name, "" );
				if ( memory::call<int>( binding.status, binding.system, &name ) == 3 )
					result = model_resource( path );
			}
			memory::call<void>( binding.destroy, &name, 0 );
			if ( !result || !memory::safe_read<std::uintptr_t>( result ).value_or( 0 ) ) {
				retry[path] = now + std::chrono::seconds( 2 );
				return 0;
			}
			return result;
		}

		std::string default_agent_path( int team )
		{
			const auto name = team == 3 ? "customplayer_ct_map_based" : "customplayer_t_map_based";
			const econ_item_system::item_def* match{};
			for ( const auto& def : g_econ_item_system.item_defs() ) {
				if ( def.name != name || def.category != econ_item_system::item_category::agent || def.team() != team ) continue;
				if ( match ) return {};
				match = &def;
			}
			if ( !match ) return {};
			const auto prefix = team == 3 ? "agents/models/ctm_" : "agents/models/tm_";
			return match->model_player.starts_with( prefix ) ? match->model_player : std::string{};
		}

		std::uintptr_t default_agent_model( int team )
		{
			return model_resource( default_agent_path( team ) );
		}

		struct pawn_collision_binding {
			std::uintptr_t set_bounds{};
			std::uint32_t collision{}, mins{}, maxs{}, movement{}, duck_amount{};
		};
		const pawn_collision_binding& pawn_collision( )
		{
			const auto discover = []() -> pawn_collision_binding {
				const auto model_set = knife_model().model_set;
				const auto module = memory::find_module( "libclient.so" );
				const auto collision = systems::schemas::try_lookup( "C_BaseModelEntity", fnv1a::runtime_hash( "m_Collision" ) );
				const auto mins = systems::schemas::try_lookup( "CCollisionProperty", fnv1a::runtime_hash( "m_vecMins" ) );
				const auto maxs = systems::schemas::try_lookup( "CCollisionProperty", fnv1a::runtime_hash( "m_vecMaxs" ) );
				if ( !model_set || !module || !collision || !mins || !maxs ) return {};

				pawn_collision_binding out{};
				out.collision = *collision;
				out.mins = *mins;
				out.maxs = *maxs;
				out.movement = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pMovementServices" ) ).value_or( 0 );
				out.duck_amount = systems::schemas::try_lookup( "CCSPlayer_MovementServices", fnv1a::runtime_hash( "m_flDuckAmount" ) ).value_or( 0 );

				const auto in_exec = [&]( std::uintptr_t address ) {
					return std::any_of( module->segments.begin(), module->segments.end(), [&]( const auto& segment ) {
						return segment.executable && address >= segment.begin && address < segment.end;
					} );
				};
				std::array<std::byte, 512> setter_code{};
				const auto call_site = memory::copy_read( model_set, setter_code.data(), setter_code.size() )
					? memory::resolve_in_bytes( setter_code, "4c 89 e7 4c 89 f6 e8 ? ? ? ? 49 8b 04 24 4c 89 e7 48 8b 80 ? ? ? ?", model_set )
					: 0;
				const auto rel1 = call_site ? memory::safe_read<std::int32_t>( call_site + 7 ) : std::nullopt;
				const auto helper = rel1 ? call_site + 11 + *rel1 : 0;
				std::array<std::byte, 256> helper_code{};
				const auto col_site = in_exec( helper ) && memory::copy_read( helper, helper_code.data(), helper_code.size() )
					? memory::resolve_in_bytes( helper_code, "48 8d bb ? ? ? ? e8 ? ? ? ?", helper )
					: 0;
				const auto rel2 = col_site && memory::safe_read<std::uint32_t>( col_site + 3 ) == out.collision
					? memory::safe_read<std::int32_t>( col_site + 8 )
					: std::nullopt;
				const auto sb = rel2 ? col_site + 12 + *rel2 : 0;
				std::array<std::byte, 64> sb_code{};
				const auto sb_site = in_exec( sb ) && memory::copy_read( sb, sb_code.data(), sb_code.size() )
					? memory::resolve_in_bytes( sb_code, "f3 0f 10 5f ? 0f 2e 1e f3 0f 10 4f ?", sb )
					: 0;
				if ( sb_site && memory::safe_read<std::uint8_t>( sb_site + 4 ) == out.mins && memory::safe_read<std::uint8_t>( sb_site + 12 ) == out.maxs )
					out.set_bounds = sb;
				else
					diagnostic_once( "[agentchanger] SetBounds pattern unavailable; using schema fallback" );

				return out;
			};

			static pawn_collision_binding binding{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !binding.collision ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); binding = discover(); }
			}
			return binding;
		}

		bool valid_player_hull( const math::vector3& mins, const math::vector3& maxs )
		{
			const auto finite = std::isfinite( mins.x ) && std::isfinite( mins.y ) && std::isfinite( mins.z ) &&
				std::isfinite( maxs.x ) && std::isfinite( maxs.y ) && std::isfinite( maxs.z );
			return finite && std::abs( mins.x + 16.f ) <= .5f && std::abs( mins.y + 16.f ) <= .5f && std::abs( mins.z ) <= .5f &&
				std::abs( maxs.x - 16.f ) <= .5f && std::abs( maxs.y - 16.f ) <= .5f && maxs.z >= 36.f && maxs.z <= 73.f;
		}

		std::pair<math::vector3, math::vector3> target_player_hull( std::uintptr_t pawn, const pawn_collision_binding& bounds )
		{
			if ( bounds.collision && bounds.mins && bounds.maxs ) {
				const auto cur_min = memory::safe_read<math::vector3>( pawn + bounds.collision + bounds.mins );
				const auto cur_max = memory::safe_read<math::vector3>( pawn + bounds.collision + bounds.maxs );
				if ( cur_min && cur_max && valid_player_hull( *cur_min, *cur_max ) ) return { *cur_min, *cur_max };
			}
			float duck = 0.f;
			if ( bounds.movement && bounds.duck_amount ) {
				const auto services = memory::safe_read<std::uintptr_t>( pawn + bounds.movement ).value_or( 0 );
				const auto raw = services ? memory::safe_read<float>( services + bounds.duck_amount ) : std::nullopt;
				if ( raw && std::isfinite( *raw ) ) duck = *raw;
			}
			return { math::vector3{ -16.f, -16.f, 0.f }, math::vector3{ 16.f, 16.f, duck >= .5f ? 54.f : 72.f } };
		}

#if defined(VELOCITY_DEVELOPMENT)
		struct hull_snapshot {
			bool has_before{}, has_after{}, has_restored{}, used_native{};
			math::vector3 before_min{}, before_max{}, after_min{}, after_max{}, restored_min{}, restored_max{};
		};
#else
		struct hull_snapshot {};
#endif

		void set_pawn_model( std::uintptr_t pawn, std::uintptr_t model, [[maybe_unused]] hull_snapshot* diag = nullptr )
		{
			const auto& native = knife_model();
			const auto& bounds = pawn_collision();
			const auto [ target_min, target_max ] = target_player_hull( pawn, bounds );
#if defined(VELOCITY_DEVELOPMENT)
			const auto read_bounds = [&]( math::vector3& out_min, math::vector3& out_max ) -> bool {
				if ( !bounds.collision || !bounds.mins || !bounds.maxs ) return false;
				const auto mn = memory::safe_read<math::vector3>( pawn + bounds.collision + bounds.mins );
				const auto mx = memory::safe_read<math::vector3>( pawn + bounds.collision + bounds.maxs );
				if ( !mn || !mx ) return false;
				out_min = *mn;
				out_max = *mx;
				return true;
			};
			if ( diag ) diag->has_before = read_bounds( diag->before_min, diag->before_max );
#endif
			memory::call<void>( native.model_set, pawn, model );
#if defined(VELOCITY_DEVELOPMENT)
			if ( diag ) diag->has_after = read_bounds( diag->after_min, diag->after_max );
#endif
			if ( bounds.collision && bounds.mins && bounds.maxs ) {
				if ( bounds.set_bounds ) memory::call<void>( bounds.set_bounds, pawn + bounds.collision, &target_min, &target_max );
				else {
					( void )memory::safe_write( pawn + bounds.collision + bounds.mins, target_min );
					( void )memory::safe_write( pawn + bounds.collision + bounds.maxs, target_max );
				}
			}
#if defined(VELOCITY_DEVELOPMENT)
			if ( diag ) {
				diag->used_native = bounds.set_bounds != 0;
				diag->has_restored = read_bounds( diag->restored_min, diag->restored_max );
			}
#endif
		}

#if defined(VELOCITY_DEVELOPMENT)
		using pose_clock = std::chrono::steady_clock;
		struct agent_pose_window {
			std::uint32_t handle{};
			bool custom{};
			pose_clock::time_point until{}, next{};
			bool has_baseline{};
			std::uintptr_t scene{}, model{}, bone_cache{};
			std::uint16_t bone_count{};
			std::optional<float> spawn_time;
			std::optional<math::vector3> angles, origin, bone;
			float max_yaw{}, max_origin{}, max_bone{};
			unsigned frames{}, bone_frames{}, resets{}, zero_bones{};
		};
		agent_pose_window pose_window;

		void watch_agent_pose( std::uint32_t handle, bool custom )
		{
			const auto now = pose_clock::now( );
			pose_window = { handle, custom, now + std::chrono::seconds( 6 ), now + std::chrono::seconds( 1 ) };
		}

		void clear_agent_pose_samples( )
		{
			pose_window.angles.reset( );
			pose_window.origin.reset( );
			pose_window.bone.reset( );
		}

		void sample_agent_pose( const entity_record& pawn )
		{
			const auto now = pose_clock::now( );
			auto& sample = pose_window;
			if ( sample.handle != pawn.handle || now >= sample.until ) return;

			const auto* layout = velocity::game::current_player_bindings( );
			if ( !layout || !layout->scene || !layout->origin ) return;
			const auto scene = memory::safe_read<std::uintptr_t>( pawn.object + layout->scene ).value_or( 0 );
			const auto rotation = combat_offset( { "CGameSceneNode", "m_angAbsRotation" } );
			if ( !scene || !rotation ) return;

			const auto& native = knife_model();
			const auto model_handle = memory::safe_read<std::uintptr_t>( scene + native.model_state + native.model_handle ).value_or( 0 );
			static const auto spawn_offset = systems::schemas::try_lookup( "C_CSPlayerPawnBase", fnv1a::runtime_hash( "m_flLastSpawnTimeIndex" ) );
			auto spawn_time = spawn_offset ? memory::safe_read<float>( pawn.object + *spawn_offset ) : std::nullopt;
			if ( spawn_time && !std::isfinite( *spawn_time ) ) spawn_time.reset( );

			const auto& bones = layout->bones;
			const auto cache = bones.cache && bones.count && bones.stride >= sizeof( math::vector3 ) && bones.position <= bones.stride - sizeof( math::vector3 )
				? memory::safe_read<std::uintptr_t>( scene + bones.cache ).value_or( 0 ) : 0;
			const auto count = cache ? memory::safe_read<std::uint16_t>( scene + bones.count ).value_or( 0 ) : 0;
			if ( sample.has_baseline && ( sample.scene != scene || sample.model != model_handle || sample.bone_cache != cache ||
				sample.bone_count != count || sample.spawn_time != spawn_time ) ) {
				++sample.resets;
				clear_agent_pose_samples( );
			}
			sample.has_baseline = true;
			sample.scene = scene;
			sample.model = model_handle;
			sample.bone_cache = cache;
			sample.bone_count = count;
			sample.spawn_time = spawn_time;

			const auto angles = memory::safe_read<math::vector3>( scene + rotation );
			const auto origin = memory::safe_read<math::vector3>( scene + layout->origin );
			const auto finite = []( const math::vector3& v ) {
				return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
			};
			if ( !angles || !origin || !finite( *angles ) || !finite( *origin ) ) return;

			if ( sample.angles ) sample.max_yaw = std::max( sample.max_yaw, std::abs( std::remainder( angles->y - sample.angles->y, 360.f ) ) );
			if ( sample.origin ) sample.max_origin = std::max( sample.max_origin, ( *origin - *sample.origin ).length( ) );
			sample.angles = *angles;
			sample.origin = *origin;
			++sample.frames;

			const auto bone = count > 0 && count <= 1024 ? memory::safe_read<math::vector3>( cache + bones.position ) : std::nullopt;
			if ( bone && finite( *bone ) )
			{
				if ( bone->length_sqr( ) < 1.f && origin->length_sqr( ) > 100.f ) {
					++sample.zero_bones;
					sample.bone.reset( );
				}
				else {
					const auto relative = *bone - *origin;
					if ( sample.bone ) sample.max_bone = std::max( sample.max_bone, ( relative - *sample.bone ).length( ) );
					sample.bone = relative;
					++sample.bone_frames;
				}
			}
			else sample.bone.reset( );

			if ( now < sample.next ) return;
			velocity::debug::log( "[agent-pose] handle=%u custom=%d frames=%u bone_frames=%u yaw_delta_max=%.2f origin_step_max=%.2f bone_step_max=%.2f resets=%u zero_bones=%u",
				sample.handle, sample.custom, sample.frames, sample.bone_frames, sample.max_yaw, sample.max_origin, sample.max_bone, sample.resets, sample.zero_bones );
			sample.next = now + std::chrono::seconds( 1 );
			sample.frames = sample.bone_frames = sample.resets = sample.zero_bones = 0;
			sample.max_yaw = sample.max_origin = sample.max_bone = 0.f;
		}

		void sample_agent_pose_after_stage( )
		{
			if ( !pose_window.handle || pose_clock::now( ) >= pose_window.until || !combat_bindings_ready() ) return;
			const auto entities = velocity::game::runtime_entities();
			const auto local = velocity::game::latest_local_player();
			const auto pawn = entities && local && local->alive() ? entities->by_handle( local->pawn_handle ) : std::nullopt;
			if ( !pawn ) { clear_agent_pose_samples(); return; }
			sample_agent_pose( *pawn );
		}
#endif

		void update_agent( const entity_record& pawn, int team )
		{
			const auto& native = knife_model();
			const auto player = velocity::game::current_player_bindings();
			const auto pawn_table = player ? player->pawn_vtable : 0;
			if ( !native.model_set || !pawn_table || memory::safe_read<std::uintptr_t>( pawn.object ) != pawn_table || ( team != 2 && team != 3 ) ) return;
			const auto scene = memory::safe_read<std::uintptr_t>( pawn.object + native.scene ).value_or( 0 );
			if ( !scene || memory::safe_read<std::uintptr_t>( scene + native.owner ) != pawn.object ) return;
			const auto read_model = [&]() { return memory::safe_read<std::uintptr_t>( scene + native.model_state + native.model_handle ).value_or( 0 ); };
			const auto current = read_model();
			if ( !current || !memory::safe_read<std::uintptr_t>( current ).value_or( 0 ) ) return;
			const auto& path = team == 3 ? agent_snapshot.ct : agent_snapshot.t;
			const bool custom = team == 3 ? agent_snapshot.ct_custom : agent_snapshot.t_custom;
			if ( team == 3 ? agent_snapshot.ct_pending : agent_snapshot.t_pending ) return;
			static const auto spawn_offset = systems::schemas::try_lookup( "C_CSPlayerPawnBase", fnv1a::runtime_hash( "m_flLastSpawnTimeIndex" ) );
			auto spawn_time = spawn_offset ? memory::safe_read<float>( pawn.object + *spawn_offset ) : std::nullopt;
			if ( spawn_time && !std::isfinite( *spawn_time ) ) spawn_time.reset( );
			const agent_models::lifetime life{ scene, spawn_time };
			const bool same_pawn = active_agent && active_agent->pawn == pawn.object && active_agent->identity == pawn.identity && active_agent->handle == pawn.handle;
			const bool same_team = same_pawn && active_agent->team == team;
			const bool same_life = same_team && active_agent->life == life && !active_agent->reapply;
			const bool same_selection = same_life && active_agent->path == path && active_agent->custom == custom;
			if ( same_selection && active_agent->applied_model == current ) return;
			if ( same_selection && custom && std::chrono::steady_clock::now( ) < active_agent->next_reapply ) return;

			const auto model_name = systems::schemas::try_lookup( "CModelState", fnv1a::runtime_hash( "m_ModelName" ) );
			std::uintptr_t server_model{};
			std::string server_name;
			if ( model_name ) {
				const auto name_ptr = memory::safe_read<std::uintptr_t>( scene + native.model_state + *model_name ).value_or( 0 );
				server_name = memory::read_string( name_ptr, 256 );
				const auto prefix = team == 3 ? "agents/models/ctm_" : "agents/models/tm_";
				if ( server_name.starts_with( prefix ) && server_name.ends_with( ".vmdl" ) ) server_model = model_resource( server_name );
			}
			const auto previous_override = active_agent ? active_agent->applied_model : 0;
			if ( active_agent && !same_team ) {
				if ( current == active_agent->applied_model && path.empty() ) {
					const auto replacement = agent_models::transition_target( server_model, previous_override, default_agent_model( team ) );
					if ( !replacement ) return;
					set_pawn_model( pawn.object, replacement );
					if ( read_model() != replacement ) return;
					active_agent.reset();
					return;
				}
				active_agent.reset();
			}
			if ( path.empty() ) {
				if ( !active_agent ) {
					// A respawn can discard our state while the pawn still holds the previous team's model.
					const auto opposite = team == 3 ? "agents/models/tm_" : "agents/models/ctm_";
					if ( server_name.starts_with( opposite ) && model_resource( server_name ) == current ) {
						const auto replacement = default_agent_model( team );
						if ( replacement ) set_pawn_model( pawn.object, replacement );
					}
					return;
				}
				hull_snapshot hull{};
				if ( current == active_agent->applied_model )
				{
					if ( !active_agent->original_model || !memory::safe_read<std::uintptr_t>( active_agent->original_model ).value_or( 0 ) )
					{
						diagnostic_once( "[agentchanger] original model unavailable during restore" );
						return;
					}
					set_pawn_model( pawn.object, active_agent->original_model, &hull );
					if ( read_model( ) != active_agent->original_model )
					{
						diagnostic_once( "[agentchanger] model restore not confirmed" );
						return;
					}
				}
#if defined(VELOCITY_DEVELOPMENT)
				const auto restored = read_model( );
				velocity::debug::log( "[agent-life] disabled handle=%u original=%d replaced=%d hull_native=%d after_z=%.1f..%.1f restored_z=%.1f..%.1f",
					pawn.handle, restored == active_agent->original_model, current == active_agent->applied_model && restored != current,
					hull.used_native, hull.has_after ? hull.after_min.z : -1.f, hull.has_after ? hull.after_max.z : -1.f,
					hull.has_restored ? hull.restored_min.z : -1.f, hull.has_restored ? hull.restored_max.z : -1.f );
				if ( active_agent->custom && restored == active_agent->original_model ) watch_agent_pose( pawn.handle, false );
#endif
				active_agent.reset( );
				return;
			}
			const auto desired = custom ? custom_model_resource( path ) : model_resource( path );
			if ( !desired ) { diagnostic_once( "[agentchanger] model resource unavailable" ); return; }
			if ( !active_agent ) {
				if ( !custom && current == desired && server_model == desired ) return;
				// ModelName changes with SetModel, so it is a usable original only while it
				// still describes the current unmodified model of this team.
				auto original = agent_models::original( current, server_model, previous_override, desired, 0 );
				if ( !original ) original = default_agent_model( team );
				if ( !original ) { diagnostic_once( "[agentchanger] team default model unavailable" ); return; }
				active_agent = agent_state{ pawn.object, pawn.identity, original, 0, pawn.handle, team };
			}
			else if ( active_agent->applied_model && current != active_agent->applied_model && current != desired )
				if ( current == server_model ) active_agent->original_model = server_model;
			if ( current != desired || !same_life ) {
				if ( custom && current == desired )
				{
					const auto original = active_agent->original_model;
					if ( !original || original == desired || !memory::safe_read<std::uintptr_t>( original ).value_or( 0 ) ) return;
					set_pawn_model( pawn.object, original );
					if ( read_model() != original ) { diagnostic_once( "[agentchanger] model reset not confirmed" ); return; }
				}

				active_agent->next_reapply = std::chrono::steady_clock::now( ) + std::chrono::milliseconds( 250 );
				hull_snapshot hull{};
				set_pawn_model( pawn.object, desired, &hull );
				if ( read_model() != desired ) { diagnostic_once( "[agentchanger] model update not confirmed" ); return; }
				velocity::debug::log( "[agentchanger] model applied team=%d path=%s", team, path.c_str() );
#if defined(VELOCITY_DEVELOPMENT)
				velocity::debug::log( "[agent-life] applied handle=%u scene=%p spawn=%.3f new_life=%d reset=%d custom=%d hull_native=%d after_z=%.1f..%.1f restored_z=%.1f..%.1f",
					pawn.handle, reinterpret_cast<void*>( scene ), spawn_time.value_or( -1.f ), !same_life, custom && current == desired, custom,
					hull.used_native, hull.has_after ? hull.after_min.z : -1.f, hull.has_after ? hull.after_max.z : -1.f,
					hull.has_restored ? hull.restored_min.z : -1.f, hull.has_restored ? hull.restored_max.z : -1.f );
				if ( custom ) watch_agent_pose( pawn.handle, true );
#endif
			}
			active_agent->applied_model = desired;
			active_agent->path = path;
			active_agent->custom = custom;
			active_agent->life = life;
			active_agent->reapply = false;
		}

		void restore_dead_agent( const entity_record& pawn )
		{
			if ( !active_agent || active_agent->pawn != pawn.object || active_agent->identity != pawn.identity || active_agent->handle != pawn.handle ) return;
			active_agent->reapply = true;
			const auto& native = knife_model();
			const auto scene = memory::safe_read<std::uintptr_t>( pawn.object + native.scene ).value_or( 0 );
			if ( !native.model_set || !scene || memory::safe_read<std::uintptr_t>( scene + native.owner ) != pawn.object ) return;
			const auto current = memory::safe_read<std::uintptr_t>( scene + native.model_state + native.model_handle ).value_or( 0 );
			if ( current == active_agent->applied_model && current != active_agent->original_model ) {
				if ( !active_agent->original_model || !memory::safe_read<std::uintptr_t>( active_agent->original_model ).value_or( 0 ) ) return;
				set_pawn_model( pawn.object, active_agent->original_model );
				if ( memory::safe_read<std::uintptr_t>( scene + native.model_state + native.model_handle ) != active_agent->original_model ) return;
			}
			active_agent.reset();
		}

		bool set_knife_model( std::uintptr_t weapon, std::uint32_t subclass, std::uintptr_t model )
		{
			const auto& native = knife_model();
			const auto before = knife_scene_model( weapon );
			if ( !before || !model || !memory::safe_read<std::uintptr_t>( model ).value_or( 0 ) ) return false;
			if ( !memory::safe_write( weapon + native.subclass, subclass ) ) return false;
			memory::call<void>( native.subclass_update, weapon );
			if ( !memory::safe_read<std::uintptr_t>( weapon + native.subclass + 8 ).value_or( 0 ) ) return false;
			memory::call<void>( native.model_set, weapon, model );
			const auto after = knife_scene_model( weapon );
			return after && after->first == before->first && after->second == model;
		}

		struct glove_attribute_binding { std::uintptr_t set{}, lookup{}, remove{}, invalidate{}; std::uint32_t list{}, count{}, data{}, stride{}, definition{}, value{}, bonus{}; };
		const glove_attribute_binding& glove_attributes( )
		{
			const auto discover = []() -> glove_attribute_binding {
				const auto module = memory::find_module( "libclient.so" );
				const auto list = systems::schemas::try_lookup( "C_EconItemView", fnv1a::runtime_hash( "m_AttributeList" ) );
				const auto attributes = systems::schemas::try_lookup( "CAttributeList", fnv1a::runtime_hash( "m_Attributes" ) );
				const auto definition = systems::schemas::try_lookup( "CEconItemAttribute", fnv1a::runtime_hash( "m_iAttributeDefinitionIndex" ) );
				const auto value = systems::schemas::try_lookup( "CEconItemAttribute", fnv1a::runtime_hash( "m_flValue" ) );
				const auto bonus = systems::schemas::try_lookup( "CEconItemAttribute", fnv1a::runtime_hash( "m_bSetBonus" ) );
				if ( !module || !list || !attributes || !definition || !value || !bonus ) return {};
				const auto attribute_class = systems::discover_schema_class( *module, "CEconItemAttribute" );
				if ( !attribute_class || attribute_class->size < sizeof( float ) || attribute_class->size > 127 ||
					*definition > attribute_class->size - sizeof( std::uint16_t ) || *value > attribute_class->size - sizeof( float ) || *bonus >= attribute_class->size ) return {};
				const auto setters = memory::find_patterns( *module, "55 48 89 e5 53 48 89 fb 48 8d bf ? ? ? ? 48 83 ec 08 e8 ? ? ? ? 48 89 df 48 8b 5d f8 c9 e9 ? ? ? ?" );
				const auto removers = memory::find_patterns( *module, "55 0f b7 f6 ba 01 00 00 00 48 89 e5 41 54 53 48 89 fb 48 8d bf ? ? ? ? e8 ? ? ? ? 48 89 df 49 89 c4 e8 ? ? ? ? 5b 4c 89 e0 41 5c 5d c3" );
				const auto erasers = memory::find_patterns( *module, "55 48 89 e5 41 57 41 56 49 89 fe 41 55 41 54 53 48 83 ec 28 44 8b bf ? ? ? ? 45 85 ff 0f 8e ? ? ? ? 48 8b 87 ? ? ? ?" );
				const auto erase_loop = memory::find_patterns( *module, "49 83 c4 ? 41 39 df 0f 84 ? ? ? ? 66 42 3b 74 20 ?" );
				const auto erase_exit = memory::find_patterns( *module, "48 83 c4 28 4c 89 f7 5b 41 5c 41 5d 41 5e 41 5f 5d e9 ? ? ? ?" );
				if ( setters.size() != 1 || removers.size() != 1 || memory::safe_read<std::uint32_t>( setters[0] + 11 ) != *list || memory::safe_read<std::uint32_t>( removers[0] + 21 ) != *list ) return {};
				const auto set_delta = memory::safe_read<std::int32_t>( setters[0] + 33 );
				const auto remove_delta = memory::safe_read<std::int32_t>( removers[0] + 37 );
				if ( !set_delta || !remove_delta || setters[0] + 37 + *set_delta != removers[0] + 41 + *remove_delta ) return {};
				if ( erasers.size() != 1 || erase_loop.size() != 1 ||
					erase_loop[0] < erasers[0] || erase_loop[0] - erasers[0] > 128 ) return {};
				const auto count_field = memory::safe_read<std::uint32_t>( erasers[0] + 23 );
				const auto data_field = memory::safe_read<std::uint32_t>( erasers[0] + 39 );
				if ( !count_field || !data_field || *count_field != *list + *attributes || *data_field != *count_field + sizeof( std::uintptr_t ) ||
					memory::safe_read<std::uint8_t>( erase_loop[0] + 3 ) != attribute_class->size ||
					memory::safe_read<std::uint8_t>( erase_loop[0] + 18 ) != *definition ) return {};
				std::uintptr_t exit{};
				for ( const auto candidate : erase_exit ) if ( candidate >= erasers[0] && candidate - erasers[0] < 512 ) {
					if ( exit ) return {};
					exit = candidate;
				}
				if ( !exit ) return {};
				const auto erase_delta = memory::safe_read<std::int32_t>( exit + 18 );
				if ( !erase_delta || exit + 22 + *erase_delta != setters[0] + 37 + *set_delta ) return {};
				const auto body_delta = memory::safe_read<std::int32_t>( setters[0] + 20 );
				if ( !body_delta ) return {};
				const auto bodies = memory::find_patterns( *module, "48 63 43 ? 85 c0 0f 8e ? ? ? ? 48 8d 14 c0 45 31 e4" );
				const auto layout = memory::find_patterns( *module, "49 83 c4 ? 49 39 d4 74 ? 4c 8b 6b ? 4d 01 e5 41 80 7d ? 00" );
				const auto fields = memory::find_patterns( *module, "49 8b 06 45 0f b7 7d ? 48 8b 00" );
				const auto values = memory::find_patterns( *module, "f3 0f 10 5d ? 41 0f 2e 5d ? 0f 8a ? ? ? ?" );
				const auto stride_shift = memory::find_patterns( *module, "48 c1 e2 ? eb ? 0f 1f 80 00 00 00 00 41 0f b7 46 ?" );
				const auto body = setters[0] + 24 + *body_delta;
				const auto shift = stride_shift.size() == 1 ? memory::safe_read<std::uint8_t>( stride_shift[0] + 3 ) : std::nullopt;
				if ( bodies.size() != 1 || layout.size() != 1 || fields.size() != 1 || values.size() != 1 || stride_shift.size() != 1 || bodies[0] < body || bodies[0] - body > 128 ||
					 layout[0] < body || layout[0] - body > 256 || fields[0] < body || fields[0] - body > 256 ||
					 values[0] < body || values[0] - body > 256 || stride_shift[0] < bodies[0] || stride_shift[0] - bodies[0] > 64 ||
					 memory::safe_read<std::uint8_t>( bodies[0] + 3 ) != *attributes ||
					 !shift || *shift > 3 || attribute_class->size != ( 9u << *shift ) ||
					 memory::safe_read<std::uint8_t>( layout[0] + 3 ) != attribute_class->size ||
					 memory::safe_read<std::uint8_t>( layout[0] + 12 ) != *data_field - *list ||
					 memory::safe_read<std::uint8_t>( layout[0] + 19 ) != *bonus ||
					 memory::safe_read<std::uint8_t>( fields[0] + 7 ) != *definition ||
					 memory::safe_read<std::uint8_t>( values[0] + 9 ) != *value ) return {};
				return { setters[0], removers[0], erasers[0], setters[0] + 37 + *set_delta, *list,
					*count_field - *list, *data_field - *list, attribute_class->size, *definition, *value, *bonus };
			};
			static glove_attribute_binding binding{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !( binding.set ) ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); binding = discover(); }
			}
			return binding;
		}

		std::optional<std::array<glove_state::attribute, 3>> read_glove_attributes( std::uintptr_t item )
		{
			const auto& binding = glove_attributes();
			if ( !binding.set || !binding.lookup || !binding.remove ) return {};
			const auto list = item + binding.list;
			const auto count = memory::safe_read<int>( list + binding.count );
			const auto data = memory::safe_read<std::uintptr_t>( list + binding.data );
			if ( !count || *count < 0 || *count > 1024 || !data || ( *count && !*data ) ) return {};
			std::array<glove_state::attribute, 3> result{};
			for ( int i = 0; i < *count; ++i ) {
				const auto at = *data + std::size_t(i) * binding.stride;
				const auto id = memory::safe_read<std::uint16_t>( at + binding.definition );
				const auto value = memory::safe_read<float>( at + binding.value );
				const auto bonus = memory::safe_read<std::uint8_t>( at + binding.bonus );
				if ( !id || !value || !bonus || *bonus > 1 ) return {};
				if ( *id < 6 || *id > 8 ) continue;
				// The native removal searches by index without filtering set bonuses.
				// Refuse to touch an ambiguous list instead of removing a bonus entry.
				if ( *bonus ) return {};
				auto& entry = result[*id - 6];
				if ( entry.present || !std::isfinite( *value ) ) return {};
				entry = { true, *value };
			}
			return result;
		}

		std::uintptr_t refresh_composite_material( std::uintptr_t weapon )
		{
			struct binding { std::uintptr_t method{}, callback{}, update_skin{}; std::uint32_t owner{}, count{}, extra_count{}; };
			const auto discover = []() -> binding {
				const auto client = memory::find_module( "libclient.so" );
				if ( !client ) return {};
				const auto sites = memory::find_patterns( *client,
					"44 8b 83 ? ? ? ? 45 85 c0 7f ? 8b bb ? ? ? ? 85 ff 7e ? 48 8d bb ? ? ? ? be 01 00 00 00 e8 ? ? ? ? 44 89 ee 48 89 df e8 ? ? ? ? 4c 89 e7" );
				if ( sites.size( ) != 1 ) return {};
				const auto site = sites.front();
				const auto owner = memory::safe_read<std::uint32_t>( site + 25 ).value_or( 0 );
				const auto count = memory::safe_read<std::uint32_t>( site + 3 ).value_or( 0 );
				const auto extra = memory::safe_read<std::uint32_t>( site + 14 ).value_or( 0 );
				const auto relative = memory::safe_read<std::int32_t>( site + 35 );
				if ( !relative || !owner || owner >= count || count >= extra || extra > 0x4000 ) return {};
				const auto method = site + 39 + *relative;
				const auto targets = memory::find_patterns( *client,
                    "55 48 89 e5 41 57 41 56 41 55 49 89 fd 41 54 53 48 83 ec ? 89 75 ? e8 ? ? ? ? 48 85 c0" );
				if ( std::find( targets.begin( ), targets.end( ), method ) == targets.end( ) ) return {};
				const auto callbacks = memory::find_patterns( *client,
					"48 81 ef ? ? ? ? e9 ? ? ? ?" );
				const auto bodies = memory::find_patterns( *client,
					"55 48 89 e5 41 57 41 56 41 55 41 54 53 48 83 ec 18 4c 8b b7 ? ? ? ? 4d 85 f6 0f 84 ? ? ? ? 8b 8f ? ? ? ? 49 89 fd 85 c9" );
				const auto updates = memory::find_patterns( *client,
					"48 8b 05 ? ? ? ? 80 78 58 00 75 03 c3 66 90 55 48 89 e5 41 56 41 55 41 54 41 89 f4 53 48 89 fb 48 81 ec a0 00 00 00" );
				const auto update_delta = memory::safe_read<std::int32_t>( site + 46 );
				if ( !update_delta || updates.size() != 1 || updates.front() != site + 50 + *update_delta || bodies.size() != 1 ||
					 memory::safe_read<std::uint32_t>( bodies.front() + 35 ) != count ) return {};
				std::uintptr_t callback{};
				for ( const auto thunk : callbacks )
				{
					const auto jump = memory::safe_read<std::int32_t>( thunk + 8 );
					if ( !jump || thunk + 12 + *jump != bodies.front() ||
						 memory::safe_read<std::uint32_t>( thunk + 3 ) != owner ) continue;
					if ( callback ) return {};
					callback = thunk;
				}
				return { method, callback, updates.front(), owner, count, extra };
			};
			static binding native{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !( native.method && native.callback ) ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); native = discover(); }
			}
			if ( !native.method || !native.callback ) return 0;
			const auto primary = memory::safe_read<std::uintptr_t>( weapon ).value_or( 0 );
			const auto owner = weapon + native.owner;
			const auto secondary = memory::safe_read<std::uintptr_t>( owner ).value_or( 0 );
			if ( primary < 16 || secondary < 16 ||
				 memory::safe_read<std::intptr_t>( secondary - 16 ) != -static_cast<std::intptr_t>( native.owner ) ) return 0;
			const auto type = memory::safe_read<std::uintptr_t>( primary - 8 );
			if ( !type || !*type || memory::safe_read<std::uintptr_t>( secondary - 8 ) != type ||
				 memory::safe_read<std::uintptr_t>( secondary + 4 * sizeof( std::uintptr_t ) ) != native.callback ) return 0;
			const auto count = memory::safe_read<int>( weapon + native.count );
			const auto extra = memory::safe_read<int>( weapon + native.extra_count );
			if ( !count || !extra || *count < 0 || *extra < 0 || *count > 1024 || *extra > 1024 ) return 0;
			memory::call<void>( native.method, owner, true );
			if ( !*count )
				memory::call<void>( native.callback, owner, 1 );
			return native.update_skin;
		}

		std::uintptr_t weapon_refresh( std::uintptr_t weapon )
		{
			const auto discover = []() -> std::pair<std::uintptr_t, std::size_t> {
				const auto module = memory::find_module( "libclient.so" );
				if ( !module ) return {};
				const auto base_table = memory::find_vtable_by_rtti( module->base, "C_CSWeaponBaseGun" );
				if ( !base_table ) return {};
				const auto candidates = memory::find_patterns( *module,
					"55 48 89 e5 41 54 41 89 f4 53 48 89 fb e8 ? ? ? ? 48 89 df e8 ? ? ? ? 48 85 c0 74 ? 48 89 df e8 ? ? ? ? 8b 90 ? ? ? ? 8b 80 ? ? ? ? 48 c1 e2 20 48 09 c2" );
				if ( candidates.size() != 1 ) return {};
				const auto method = candidates.front();
				for ( std::size_t slot = 0; slot < 32; ++slot )
					if ( memory::safe_read<std::uintptr_t>( base_table + slot * sizeof( std::uintptr_t ) ) == method )
						return { method, slot };
				return {};
			};
			static std::pair<std::uintptr_t, std::size_t> binding{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !( binding.first ) ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); binding = discover(); }
			}
			if ( !binding.first ) return 0;
			const auto table = memory::safe_read<std::uintptr_t>( weapon );
			return table && memory::safe_read<std::uintptr_t>( *table + binding.second * sizeof( std::uintptr_t ) ) == binding.first
				? binding.first : 0;
		}

		std::uintptr_t glove_pawn_refresh( std::uintptr_t pawn )
		{
			const auto discover = []() -> std::pair<std::uintptr_t, std::size_t> {
				const auto module = memory::find_module( "libclient.so" );
				if ( !module ) return {};
				const auto table = memory::find_vtable_by_rtti( module->base, "C_CSPlayerPawn" );
				const auto methods = memory::find_patterns( *module,
					"55 48 89 e5 41 55 41 54 53 48 89 fb 48 83 ec 18 e8 ? ? ? ? 0f b6 83 ? ? ? ? 38 83 ? ? ? ? 74 ? 80 bb ? ? ? ? 00" );
				if ( !table || methods.size() != 1 ) return {};
				for ( std::size_t slot = 0; slot < 32; ++slot )
					if ( memory::safe_read<std::uintptr_t>( table + slot * sizeof( std::uintptr_t ) ) == methods[0] ) return { methods[0], slot };
				return {};
			};
			static std::pair<std::uintptr_t, std::size_t> binding{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !( binding.first ) ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); binding = discover(); }
			}
			if ( !binding.first ) return 0;
			const auto table = memory::safe_read<std::uintptr_t>( pawn );
			return table && memory::safe_read<std::uintptr_t>( *table + binding.second * sizeof( std::uintptr_t ) ) == binding.first ? binding.first : 0;
		}

		void update_glove_bodygroups( std::uintptr_t pawn )
		{
			struct binding { std::uintptr_t method{}, table{}; std::uint32_t team{}; };
			const auto discover = []() -> binding {
				const auto module = memory::find_module( "libclient.so" );
				const auto choices = systems::schemas::try_lookup( "C_BaseModelEntity", fnv1a::runtime_hash( "m_bodyGroupChoices" ) );
				const auto team = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_iTeamNum" ) );
				if ( !module || !choices || !team ) return {};
				const auto table = memory::find_vtable_by_rtti( module->base, "C_CSPlayerPawn" );
				const auto methods = memory::find_patterns( *module,
					"85 f6 0f 88 ? ? ? ? 55 48 89 e5 41 57 41 56 41 55 41 89 d5 41 54 41 89 f4 53 48 89 fb 48 83 ec 38 e8 ? ? ? ? 49 89 c6 48 85 c0 0f 84 ? ? ? ?" );
				if ( !table || methods.size() != 1 || memory::safe_read<std::uint32_t>( methods[0] + 0x59 ) != *choices + 12 ) return {};
				return { methods[0], table, *team };
			};
			static binding native{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !( native.method ) ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry ) { retry = now + std::chrono::seconds( 2 ); native = discover(); }
			}
			if ( !native.method || memory::safe_read<std::uintptr_t>( pawn ) != native.table ) return;
			const auto team = memory::safe_read<std::uint8_t>( pawn + native.team );
			if ( !team || ( *team != 2 && *team != 3 ) ) return;
			memory::call<void>( native.method, pawn, 0, std::uint32_t{ 1 } );
			if ( *team == 3 ) memory::call<void>( native.method, pawn, 1, std::uint32_t{ 1 } );
		}

		bool add_offset( std::uintptr_t base, std::uint32_t offset, std::uintptr_t& out )
		{
			if ( !base || base > std::numeric_limits<std::uintptr_t>::max( ) - offset ) return false;
			out = base + offset;
			return true;
		}

		std::optional<std::uintptr_t> item_view( std::uintptr_t weapon );
		using skin_selection = std::pair<const std::int16_t, settings::changer::applied_skin>;
		const skin_selection* configured_skin( std::int16_t definition, const econ_item_system::item_def* current );
		void diagnostic_once( const char* message );

		bool update_weapon_mesh( std::uintptr_t weapon, int kit, std::optional<std::uint64_t> original = {} )
		{
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return false;
			const auto setters = memory::find_patterns( *module,
				"48 39 b7 ? ? ? ? 0f 84 ? ? ? ? 55 48 89 e5 41 56 41 55 41 54 49 89 f4 53 48 8b 87 ? ? ? ? 48 89 fb 4c 8b 77 30" );
			const auto model = combat_offset( { "CSkeletonInstance", "m_modelState" } );
			const auto mask = combat_offset( { "CModelState", "m_MeshGroupMask" } );
			const auto scene = combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } );
			const auto owner = combat_offset( { "CGameSceneNode", "m_pOwner" } );
			if ( setters.size( ) != 1 || !model || !mask || !scene || !owner ||
				 memory::safe_read<std::uint32_t>( setters.front( ) + 3 ) != model + mask ) return false;
			const auto node = memory::safe_read<std::uintptr_t>( weapon + scene ).value_or( 0 );
			if ( !node || memory::safe_read<std::uintptr_t>( node + owner ) != weapon ) return false;
			const auto current = memory::safe_read<std::uint64_t>( node + model + mask );
			if ( !current ) return false;
			const auto* paint = kit > 0 ? g_econ_item_system.find_paint_kit( kit ) : nullptr;
			if ( !original && kit > 0 && !paint ) return false;
			const std::uint64_t desired = original.value_or( paint && paint->legacy_model ? 2 : 1 );
			if ( *current != desired ) memory::call<void>( setters.front( ), node, desired );
			return memory::safe_read<std::uint64_t>( node + model + mask ) == desired;
		}

		void update_hud_mesh( const velocity::game::entity_view& entities, const entity_record& pawn,
			const entity_record& weapon )
		{
			static auto next_report = std::chrono::steady_clock::time_point{};
			const auto report = [&]( const char* stage ) {
				const auto now = std::chrono::steady_clock::now();
				if ( now < next_report ) return;
				next_report = now + std::chrono::seconds( 5 );
				velocity::debug::log( "[skinchanger] hud discovery=%s weapon_handle=%u", stage, weapon.handle );
			};
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) { report( "client_missing" ); return; }
			const auto hud_table = memory::find_vtable_by_rtti( module->base, "C_CS2HudModelWeapon" );
			if ( !hud_table ) { report( "hud_rtti_missing" ); return; }
			const auto setters = memory::find_patterns( *module,
				"48 39 b7 ? ? ? ? 0f 84 ? ? ? ? 55 48 89 e5 41 56 41 55 41 54 49 89 f4 53 48 8b 87 ? ? ? ? 48 89 fb 4c 8b 77 30" );
			if ( setters.size( ) != 1 ) { report( "mesh_setter_missing_or_ambiguous" ); return; }
			const auto mask_offset = combat_offset( { "CSkeletonInstance", "m_modelState" } ) +
				combat_offset( { "CModelState", "m_MeshGroupMask" } );
			if ( memory::safe_read<std::uint32_t>( setters.front( ) + 3 ) != mask_offset ) { report( "mesh_layout_mismatch" ); return; }

			const auto item = item_view( weapon.object );
			if ( !item ) { report( "item_missing" ); return; }
			const auto definition = memory::safe_read<std::int16_t>( *item + combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } ) );
			const auto* def = definition ? g_econ_item_system.find_def( *definition ) : nullptr;
			if ( !def || ( def->category != econ_item_system::item_category::gun && def->category != econ_item_system::item_category::knife ) ) { report( "not_weapon" ); return; }
			const auto kit = memory::safe_read<int>( weapon.object + combat_offset( { "C_EconEntity", "m_nFallbackPaintKit" } ) );
			const auto* paint = kit ? g_econ_item_system.find_paint_kit( *kit ) : nullptr;

			const auto arms_handle = memory::safe_read<std::uint32_t>( pawn.object + combat_offset( { "C_CSPlayerPawn", "m_hHudModelArms" } ) );
			const auto arms = arms_handle ? entities.by_handle( *arms_handle ) : std::nullopt;
			if ( !arms ) { report( "arms_unresolved" ); return; }
			const auto scene_offset = combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } );
			const auto parent = memory::safe_read<std::uintptr_t>( arms->object + scene_offset ).value_or( 0 );
			if ( !parent ) { report( "arms_scene_missing" ); return; }
			const auto child_offset = combat_offset( { "CGameSceneNode", "m_pChild" } );
			const auto next_offset = combat_offset( { "CGameSceneNode", "m_pNextSibling" } );
			const auto owner_offset = combat_offset( { "CGameSceneNode", "m_pOwner" } );
			const auto parent_offset = combat_offset( { "CGameSceneNode", "m_pParent" } );
			const auto entity_owner_offset = combat_offset( { "C_BaseEntity", "m_hOwnerEntity" } );
			const auto effects_offset = systems::schemas::try_lookup( "C_BaseEntity", fnv1a::runtime_hash( "m_fEffects" ) );
			const auto attachment_offset = systems::schemas::try_lookup( "C_EconEntity", fnv1a::runtime_hash( "m_hViewmodelAttachment" ) );
			const auto attachment_handle = attachment_offset ? memory::safe_read<std::uint32_t>( weapon.object + *attachment_offset ) : std::nullopt;
			const auto attachment = attachment_handle ? entities.by_handle( *attachment_handle ) : std::nullopt;
			auto node = memory::safe_read<std::uintptr_t>( parent + child_offset ).value_or( 0 );
			std::uintptr_t hud_node{};
			std::uintptr_t matched_node{};
			std::array<std::uintptr_t, 32> visible_nodes{};
			unsigned candidates{}, matches{}, visible_count{};
			std::array<std::uint32_t, 32> hud_owners{};
			for ( unsigned i = 0; node && i < 32; ++i )
			{
				if ( memory::safe_read<std::uintptr_t>( node + parent_offset ) != parent ) { report( "parent_mismatch" ); return; }
				const auto owner = memory::safe_read<std::uintptr_t>( node + owner_offset ).value_or( 0 );
				if ( owner && memory::safe_read<std::uintptr_t>( owner ) == hud_table &&
					 memory::safe_read<std::uintptr_t>( owner + scene_offset ) == node )
				{
					++candidates;
					hud_node = node;
					const auto owner_handle = entity_owner_offset ? memory::safe_read<std::uint32_t>( owner + entity_owner_offset ) : std::nullopt;
					hud_owners[ candidates - 1 ] = owner_handle.value_or( 0xffffffffu );
					if ( effects_offset )
					{
						const auto effects = memory::safe_read<std::uint32_t>( owner + *effects_offset );
						// EF_NODRAW (0x20) marks inactive/holstered HUD weapon models.
						if ( effects && ( *effects & 0x20u ) == 0u )
						{
							visible_nodes[ visible_count++ ] = node;
						}
					}
					if ( ( attachment && attachment->object == owner ) || ( owner_handle && *owner_handle == weapon.handle ) )
					{
						matched_node = node;
						++matches;
					}
				}
				node = memory::safe_read<std::uintptr_t>( node + next_offset ).value_or( 0 );
			}
			if ( node || !hud_node ) { report( node ? "child_limit" : "hud_weapon_missing" ); return; }
			const std::uint64_t desired = paint && paint->legacy_model ? 2 : 1;
			const auto apply_mask = [&]( std::uintptr_t target_node ) {
				const auto current = memory::safe_read<std::uint64_t>( target_node + mask_offset );
				if ( !current ) { report( "mask_unreadable" ); return; }
				if ( *current != desired )
				{
					memory::call<void>( setters.front( ), target_node, desired );
				}
			};
			if ( candidates > 1 )
			{
				if ( matches == 1 )
				{
					apply_mask( matched_node );
					return;
				}
				if ( visible_count > 0 )
				{
					for ( unsigned i = 0; i < visible_count; ++i )
					{
						apply_mask( visible_nodes[ i ] );
					}
					return;
				}
				report( matches ? "ambiguous_weapon_links" : "multiple_unlinked_hud_weapons" );
				static auto next_detail = std::chrono::steady_clock::time_point{};
				const auto now = std::chrono::steady_clock::now();
				if ( now >= next_detail ) {
					next_detail = now + std::chrono::seconds( 5 );
					velocity::debug::log( "[skinchanger] hud links weapon=%u pawn=%u attachment=%u resolved=%d candidates=%u matches=%u visible=%u",
						weapon.handle, pawn.handle, attachment_handle.value_or( 0xffffffffu ), int( bool( attachment ) ), candidates, matches, visible_count );
					for ( unsigned i = 0; i < candidates; ++i )
						velocity::debug::log( "[skinchanger] hud candidate=%u owner_handle=%u", i, hud_owners[i] );
				}
				return;
			}
			apply_mask( hud_node );
		}

		std::optional<std::uintptr_t> item_view( std::uintptr_t weapon )
		{
			const auto manager = combat_offset( { "C_EconEntity", "m_AttributeManager" } );
			const auto item = combat_offset( { "C_AttributeContainer", "m_Item" } );
			if ( !manager || !item ) return {};
			std::uintptr_t at{};
			if ( !add_offset( weapon, manager, at ) || !add_offset( at, item, at ) ) return {};
			return at;
		}

		template <class T>
		bool write_verify( std::uintptr_t address, const T& value )
		{
			if ( const auto current = memory::safe_read<T>( address ); current && *current == value ) return true;
			return memory::safe_write( address, value ) && memory::safe_read<T>( address ) == value;
		}

		bool restore( const applied_state& state )
		{
			const auto paint = combat_offset( { "C_EconEntity", "m_nFallbackPaintKit" } );
			const auto wear = combat_offset( { "C_EconEntity", "m_flFallbackWear" } );
			const auto seed = combat_offset( { "C_EconEntity", "m_nFallbackSeed" } );
			const auto stattrak = combat_offset( { "C_EconEntity", "m_nFallbackStatTrak" } );
			const auto id_high = combat_offset( { "C_EconItemView", "m_iItemIDHigh" } );
			const auto definition = combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } );
			const auto initialized = combat_offset( { "C_EconItemView", "m_bInitialized" } );
			const auto disallow_soc = combat_offset( { "C_EconItemView", "m_bDisallowSOC" } );
			auto item = item_view( state.object );
			if ( !item ) return false;
			if ( !write_verify( state.object + paint, state.original_paint ) || !write_verify( state.object + wear, state.original_wear ) ||
				 !write_verify( state.object + seed, state.original_seed ) || !write_verify( state.object + stattrak, state.original_stattrak ) ||
				 !write_verify( *item + id_high, state.original_item_id_high ) ||
				 !write_verify( *item + combat_offset( { "C_EconItemView", "m_iItemIDLow" } ), state.original_item_id_low ) ||
				 !write_verify( *item + combat_offset( { "C_EconItemView", "m_iItemID" } ), state.original_item_id ) ||
				 !write_verify( *item + initialized, state.original_initialized ) || !write_verify( *item + disallow_soc, state.original_disallow_soc ) ||
				 !write_verify( *item + definition, state.original_definition ) ) return false;
			if ( state.original_subclass && state.original_model ) {
				if ( !set_knife_model( state.object, *state.original_subclass, state.original_model ) ) {
					velocity::debug::log( "[skinchanger] knife model restore failed handle=%u", state.handle );
					return false;
				}
			}
			if ( const auto refresh = weapon_refresh( state.object ) )
			{
				( void )update_weapon_mesh( state.object, state.original_paint, state.original_mesh );
				// The native refresh populates the item attributes from the fallback
				// fields. Invalidate composite materials only after those are current.
				memory::call<void>( refresh, state.object, 1 );
				const auto update_skin = refresh_composite_material( state.object );
				if ( update_skin ) memory::call<void>( update_skin, state.object, false );
			}
			return true;
		}

		bool restore_gloves( const glove_state& state )
		{
			const auto gloves = combat_offset( { "C_CSPlayerPawn", "m_EconGloves" } );
			const auto changed = combat_offset( { "C_CSPlayerPawn", "m_nEconGlovesChanged" } );
			const auto reapply = combat_offset( { "C_CSPlayerPawn", "m_bNeedToReApplyGloves" } );
			const auto definition = combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } );
			const auto high = combat_offset( { "C_EconItemView", "m_iItemIDHigh" } );
			const auto low = combat_offset( { "C_EconItemView", "m_iItemIDLow" } );
			const auto initialized = combat_offset( { "C_EconItemView", "m_bInitialized" } );
			const auto disallow_soc = combat_offset( { "C_EconItemView", "m_bDisallowSOC" } );
			const auto account = systems::schemas::try_lookup( "C_EconItemView", fnv1a::runtime_hash( "m_iAccountID" ) );
			const auto restore_material = systems::schemas::try_lookup( "C_EconItemView", fnv1a::runtime_hash( "m_bRestoreCustomMaterialAfterPrecache" ) );
			std::uintptr_t item{};
			if ( !account || !restore_material || !add_offset( state.pawn, gloves, item ) ) return false;
			const auto& binding = glove_attributes();
			if ( !binding.set || !binding.lookup || !binding.remove || !read_glove_attributes( item ) ) return false;
			constexpr std::array names{ "set item texture prefab", "set item texture seed", "set item texture wear" };
			for ( std::size_t i = 0; i < names.size(); ++i ) {
				if ( state.original_attributes[i].present ) memory::call<void>( binding.set, item, names[i], state.original_attributes[i].value );
				else memory::call<void>( binding.remove, item, static_cast<std::uint16_t>( i + 6 ) );
			}
			const auto restored = read_glove_attributes( item );
			if ( !restored ) return false;
			for ( std::size_t i = 0; i < names.size(); ++i )
				if ( (*restored)[i].present != state.original_attributes[i].present ||
					( (*restored)[i].present && (*restored)[i].value != state.original_attributes[i].value ) ) return false;
			if ( !write_verify( item + definition, static_cast<std::uint16_t>( state.original_definition ) ) ||
				 !write_verify( item + combat_offset( { "C_EconItemView", "m_iItemID" } ), state.original_item_id ) ||
				 !write_verify( item + high, state.original_item_id_high ) || !write_verify( item + low, state.original_item_id_low ) ||
				 !write_verify( item + *account, state.original_account_id ) || !write_verify( item + *restore_material, state.original_restore_material ) ||
				 !write_verify( item + initialized, state.original_initialized ) || !write_verify( item + disallow_soc, state.original_disallow_soc ) ||
				 !write_verify( state.pawn + reapply, std::uint8_t( 1 ) ) ) return false;
			const auto old_changed = memory::safe_read<std::uint8_t>( state.pawn + changed ).value_or( state.original_changed );
			if ( !write_verify( state.pawn + changed, std::uint8_t( old_changed + 1 ) ) ) return false;
			memory::call<void>( binding.invalidate, item );
			if ( const auto refresh = glove_pawn_refresh( state.pawn ) ) memory::call<void>( refresh, state.pawn, 1 );
			update_glove_bodygroups( state.pawn );
			return true;
		}

		std::optional<applied_state> capture( const entity_record& weapon, std::uintptr_t item )
		{
			const auto paint = memory::safe_read<int>( weapon.object + combat_offset( { "C_EconEntity", "m_nFallbackPaintKit" } ) );
			const auto wear = memory::safe_read<float>( weapon.object + combat_offset( { "C_EconEntity", "m_flFallbackWear" } ) );
			const auto seed = memory::safe_read<int>( weapon.object + combat_offset( { "C_EconEntity", "m_nFallbackSeed" } ) );
			const auto stattrak = memory::safe_read<int>( weapon.object + combat_offset( { "C_EconEntity", "m_nFallbackStatTrak" } ) );
			const auto high = memory::safe_read<int>( item + combat_offset( { "C_EconItemView", "m_iItemIDHigh" } ) );
			const auto low = memory::safe_read<std::uint32_t>( item + combat_offset( { "C_EconItemView", "m_iItemIDLow" } ) );
			const auto id = memory::safe_read<std::uint64_t>( item + combat_offset( { "C_EconItemView", "m_iItemID" } ) );
			const auto initialized = memory::safe_read<std::uint8_t>( item + combat_offset( { "C_EconItemView", "m_bInitialized" } ) );
			const auto disallow_soc = memory::safe_read<std::uint8_t>( item + combat_offset( { "C_EconItemView", "m_bDisallowSOC" } ) );
			const auto definition = memory::safe_read<std::uint16_t>( item + combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } ) );
			// The unmodified fallback can use sentinel values; retain them exactly
			// for restoration rather than rejecting an otherwise valid weapon.
			if ( !paint || !wear || !seed || !stattrak || !high || !low || !id || !initialized || !disallow_soc || !definition || !std::isfinite( *wear ) || *definition > std::numeric_limits<std::int16_t>::max( ) || *initialized > 1 || *disallow_soc > 1 ) return {};
			applied_state result{ weapon.object, weapon.identity, weapon.handle, static_cast<std::int16_t>( *definition ), *paint, *seed, *stattrak, *wear, *high, *low, *id, *initialized, *disallow_soc };
			const auto scene = combat_offset( { "C_BaseEntity", "m_pGameSceneNode" } );
			const auto owner = combat_offset( { "CGameSceneNode", "m_pOwner" } );
			const auto model = combat_offset( { "CSkeletonInstance", "m_modelState" } );
			const auto mask = combat_offset( { "CModelState", "m_MeshGroupMask" } );
			const auto node = scene ? memory::safe_read<std::uintptr_t>( weapon.object + scene ).value_or( 0 ) : 0;
			if ( node && owner && model && mask && memory::safe_read<std::uintptr_t>( node + owner ) == weapon.object )
				result.original_mesh = memory::safe_read<std::uint64_t>( node + model + mask );
			return result;
		}

		const std::pair<const std::int16_t, settings::changer::applied_skin>* configured_skin( std::int16_t definition, const econ_item_system::item_def* current )
		{
			const auto& data = settings::g_changer.skins.data;
			if ( const auto direct = data.find( definition ); direct != data.end( ) ) return &*direct;
			if ( !current || current->category != econ_item_system::item_category::knife ) return nullptr;
			for ( const auto& [ selected, skin ] : data )
			{
				const auto* candidate = g_econ_item_system.find_def( selected );
				if ( candidate && candidate->category == econ_item_system::item_category::knife && skin.paint_kit_id > 0 ) return &*data.find( selected );
			}
			return nullptr;
		}

		bool apply( const entity_record& weapon, const skin_selection* knife_selection = nullptr )
		{
			const auto item = item_view( weapon.object );
			if ( !item ) return false;
			const auto current_value = memory::safe_read<std::uint16_t>( *item + combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } ) );
			if ( !current_value || *current_value > std::numeric_limits<std::int16_t>::max( ) ) return false;
			const auto definition = static_cast<std::int16_t>( *current_value );
			const auto* current = g_econ_item_system.find_def( definition );
			const auto* selected = knife_selection ? knife_selection : configured_skin( definition, current );
			const auto existing = states.find( weapon.object );
			if ( existing != states.end( ) && ( existing->second.identity != weapon.identity || existing->second.handle != weapon.handle ) )
			{
				states.erase( existing );
			}
			if ( !selected || selected->second.paint_kit_id <= 0 )
			{
				if ( const auto state = states.find( weapon.object ); state != states.end( ) )
				{
					if ( !restore( state->second ) ) return false;
					states.erase( state );
				}
				return true;
			}
			const auto* paint = g_econ_item_system.find_paint_kit( selected->second.paint_kit_id );
			const auto* target = ( current && current->category == econ_item_system::item_category::knife )
				? g_econ_item_system.find_def( selected->first ) : current;
			if ( !paint || !target || ( current && current->category == econ_item_system::item_category::knife && target->category != econ_item_system::item_category::knife ) ) return false;
			const bool knife = target->category == econ_item_system::item_category::knife;
			if ( knife && !knife_selection ) return false;
			std::uintptr_t target_model{};
			std::optional<std::pair<std::uintptr_t, std::uintptr_t>> current_model;
			if ( knife ) {
				const auto& native = knife_model();
				current_model = knife_scene_model( weapon.object );
				if ( !current_model || !native.model_lookup || target->model_player.empty() || !target->model_player.starts_with( "weapons/" ) || !target->model_player.ends_with( ".vmdl" ) || !weapon_refresh( weapon.object ) ) {
					diagnostic_once( "[skinchanger] knife binding or ownership validation failed" );
					return false;
				}
				target_model = model_resource( target->model_player );
				if ( !target_model ) { diagnostic_once( "[skinchanger] knife model resource not ready" ); return false; }
			}
			auto state = states.find( weapon.object );
			const bool first_application = state == states.end( );
			if ( state == states.end( ) )
			{
				auto snapshot = capture( weapon, *item );
				if ( !snapshot ) return false;
				if ( knife ) {
					snapshot->original_subclass = memory::safe_read<std::uint32_t>( weapon.object + knife_model().subclass );
					if ( !snapshot->original_subclass || !current_model ) return false;
					snapshot->original_model = current_model->second;
				}
				state = states.emplace( weapon.object, *snapshot ).first;
			}
			const auto paint_offset = combat_offset( { "C_EconEntity", "m_nFallbackPaintKit" } );
			const auto wear_offset = combat_offset( { "C_EconEntity", "m_flFallbackWear" } );
			const auto seed_offset = combat_offset( { "C_EconEntity", "m_nFallbackSeed" } );
			const auto stattrak_offset = combat_offset( { "C_EconEntity", "m_nFallbackStatTrak" } );
			const auto high_offset = combat_offset( { "C_EconItemView", "m_iItemIDHigh" } );
			const auto initialized_offset = combat_offset( { "C_EconItemView", "m_bInitialized" } );
			const auto disallow_soc_offset = combat_offset( { "C_EconItemView", "m_bDisallowSOC" } );
			const auto definition_offset = combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } );
			const auto wear_value = std::clamp( std::isfinite( selected->second.wear ) ? selected->second.wear : .01f, 0.f, 1.f );
			const auto seed_value = std::clamp( selected->second.seed, 0, 1000 );
			const auto stattrak_value = selected->second.stattrak ? 1337 : -1;
			const auto target_definition = static_cast<std::uint16_t>( target->def_index );
			const auto id_offset = combat_offset( { "C_EconItemView", "m_iItemID" } );
			constexpr std::uint64_t custom_item_id = 0xf000000000000010;
			const bool paint_changed =
				first_application ||
				memory::safe_read<std::uint64_t>( *item + id_offset ) != custom_item_id ||
				memory::safe_read<int>( weapon.object + paint_offset ) != selected->second.paint_kit_id ||
				memory::safe_read<float>( weapon.object + wear_offset ) != wear_value ||
				memory::safe_read<int>( weapon.object + seed_offset ) != seed_value ||
				memory::safe_read<int>( weapon.object + stattrak_offset ) != stattrak_value;
			const auto refresh = ( target->category == econ_item_system::item_category::gun || knife )
				? weapon_refresh( weapon.object ) : 0;
			const bool written = write_verify( weapon.object + paint_offset, selected->second.paint_kit_id ) &&
				write_verify( weapon.object + wear_offset, wear_value ) &&
				write_verify( weapon.object + seed_offset, seed_value ) &&
				write_verify( weapon.object + stattrak_offset, stattrak_value ) &&
				write_verify( *item + high_offset, std::uint32_t{ 0xf0000000 } ) &&
				write_verify( *item + combat_offset( { "C_EconItemView", "m_iItemIDLow" } ), std::uint32_t{ 0x10 } ) &&
				write_verify( *item + id_offset, custom_item_id ) &&
				write_verify( *item + initialized_offset, std::uint8_t( 1 ) ) &&
				write_verify( *item + disallow_soc_offset, std::uint8_t( 0 ) ) &&
				( target_definition == *current_value || write_verify( *item + definition_offset, target_definition ) );
			if ( !written )
			{
				if ( restore( state->second ) ) states.erase( state );
				return false;
			}
			const bool model_changed = knife && ( *current_value != target_definition || !current_model || current_model->second != target_model || memory::safe_read<std::uint32_t>( weapon.object + knife_model().subclass ) != knife_subclass_token( target->def_index ) );
			if ( model_changed && !set_knife_model( weapon.object, knife_subclass_token( target->def_index ), target_model ) ) {
				diagnostic_once( "[skinchanger] knife model transition failed; restoring original" );
				if ( restore( state->second ) ) states.erase( state );
				return false;
			}
			if ( ( paint_changed || model_changed ) && ( target->category == econ_item_system::item_category::gun || knife ) )
			{
				if ( refresh )
				{
					( void )update_weapon_mesh( weapon.object, selected->second.paint_kit_id );
					memory::call<void>( refresh, weapon.object, 1 );
					const auto update_skin = refresh_composite_material( weapon.object );
					if ( update_skin ) memory::call<void>( update_skin, weapon.object, false );
				}
			}
			return true;
		}

		const std::pair<const std::int16_t, settings::changer::applied_skin>* configured_glove( )
		{
			for ( const auto& [ definition, skin ] : settings::g_changer.skins.data )
			{
				const auto* item = g_econ_item_system.find_def( definition );
				if ( item && item->category == econ_item_system::item_category::glove && skin.paint_kit_id > 0 ) return &*settings::g_changer.skins.data.find( definition );
			}
			return nullptr;
		}

		void apply_gloves( const entity_record& pawn )
		{
			const auto selected = configured_glove( );
			const auto existing = glove_states.find( pawn.object );
			if ( existing != glove_states.end( ) && ( existing->second.identity != pawn.identity || existing->second.handle != pawn.handle ) ) glove_states.erase( existing );
			if ( !selected )
			{
				if ( const auto state = glove_states.find( pawn.object ); state != glove_states.end( ) )
				{
					if ( restore_gloves( state->second ) ) glove_states.erase( state );
				}
				return;
			}
			const auto gloves = combat_offset( { "C_CSPlayerPawn", "m_EconGloves" } );
			const auto changed = combat_offset( { "C_CSPlayerPawn", "m_nEconGlovesChanged" } );
			const auto reapply = combat_offset( { "C_CSPlayerPawn", "m_bNeedToReApplyGloves" } );
			const auto definition = combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } );
			const auto high = combat_offset( { "C_EconItemView", "m_iItemIDHigh" } );
			const auto low = combat_offset( { "C_EconItemView", "m_iItemIDLow" } );
			const auto initialized = combat_offset( { "C_EconItemView", "m_bInitialized" } );
			const auto disallow_soc = combat_offset( { "C_EconItemView", "m_bDisallowSOC" } );
			const auto account = systems::schemas::try_lookup( "C_EconItemView", fnv1a::runtime_hash( "m_iAccountID" ) );
			const auto restore_material = systems::schemas::try_lookup( "C_EconItemView", fnv1a::runtime_hash( "m_bRestoreCustomMaterialAfterPrecache" ) );
			const auto steam = systems::schemas::try_lookup( "CBasePlayerController", fnv1a::runtime_hash( "m_steamID" ) );
			std::uintptr_t item{};
			if ( !account || !restore_material || !steam || !add_offset( pawn.object, gloves, item ) ) return;
			const auto local = velocity::game::latest_local_player();
			const auto entities = velocity::game::runtime_entities();
			const auto controller = local && entities && local->pawn_handle == pawn.handle ? entities->by_handle( local->controller_handle ) : std::nullopt;
			const auto steam_id = controller ? memory::safe_read<std::uint64_t>( controller->object + *steam ) : std::nullopt;
			const auto current_account = memory::safe_read<std::uint32_t>( item + *account );
			const auto current_restore = memory::safe_read<std::uint8_t>( item + *restore_material );
			if ( !steam_id || !*steam_id || !current_account || !current_restore || *current_restore > 1 ) return;
			const auto desired_account = static_cast<std::uint32_t>( *steam_id );
			const auto current = memory::safe_read<std::uint16_t>( item + definition );
			const auto current_high = memory::safe_read<int>( item + high );
			const auto current_low = memory::safe_read<int>( item + low );
			const auto current_initialized = memory::safe_read<std::uint8_t>( item + initialized );
			const auto current_disallow = memory::safe_read<std::uint8_t>( item + disallow_soc );
			const auto current_reapply = memory::safe_read<std::uint8_t>( pawn.object + reapply );
			const auto current_changed = memory::safe_read<std::uint8_t>( pawn.object + changed );
			const auto id_offset = combat_offset( { "C_EconItemView", "m_iItemID" } );
			const auto item_id = id_offset ? memory::safe_read<std::uint64_t>( item + id_offset ) : std::nullopt;
			const auto attributes = read_glove_attributes( item );
			if ( !current || !current_high || !current_low || !current_initialized || !current_disallow || !current_reapply || !current_changed || !item_id || !attributes || *current_initialized > 1 || *current_disallow > 1 ) return;
			const auto target = static_cast<std::uint16_t>( selected->first );
			const std::array values{ float( selected->second.paint_kit_id ), float( std::clamp( selected->second.seed, 0, 1000 ) ), std::clamp( selected->second.wear, 0.f, 1.f ) };
			if ( !std::isfinite( values[2] ) ) return;
			bool attributes_match = true;
			for ( std::size_t i = 0; i < values.size(); ++i ) attributes_match &= (*attributes)[i].present && (*attributes)[i].value == values[i];
			constexpr std::uint64_t custom_id = 0xf000000000000010ull;
			if ( const auto state = glove_states.find( pawn.object ); state != glove_states.end( ) && state->second.applied_definition == selected->first && state->second.applied_skin == selected->second && *current == target && *item_id == custom_id && *current_account == desired_account && *current_restore == 1 && *current_initialized == 1 && *current_disallow == 1 && attributes_match ) return;
			if ( glove_states.find( pawn.object ) == glove_states.end( ) )
			{
				if ( *current > std::numeric_limits<std::int16_t>::max( ) ) return;
				glove_states.emplace( pawn.object, glove_state{ pawn.object, pawn.identity, pawn.handle, static_cast<std::int16_t>( *current ), *current_high, *current_low, *current_initialized, *current_disallow, *current_reapply, *current_changed, selected->first, selected->second, *attributes, *item_id, *current_account, *current_restore } );
			}
			constexpr std::array names{ "set item texture prefab", "set item texture seed", "set item texture wear" };
			for ( std::size_t i = 0; i < names.size(); ++i ) memory::call<void>( glove_attributes().set, item, names[i], values[i] );
			const auto updated_attributes = read_glove_attributes( item );
			bool verified = bool( updated_attributes );
			if ( updated_attributes ) for ( std::size_t i = 0; i < values.size(); ++i ) verified &= (*updated_attributes)[i].present && (*updated_attributes)[i].value == values[i];
			const auto next_changed = std::uint8_t( *current_changed + 1 );
			const bool written = verified && write_verify( item + definition, target ) && write_verify( item + id_offset, custom_id ) && write_verify( item + high, std::uint32_t{ 0xf0000000 } ) && write_verify( item + low, std::uint32_t{ 0x10 } ) && write_verify( item + *account, desired_account ) && write_verify( item + *restore_material, std::uint8_t( 1 ) ) && write_verify( item + initialized, std::uint8_t( 1 ) ) && write_verify( item + disallow_soc, std::uint8_t( 1 ) ) && write_verify( pawn.object + reapply, std::uint8_t( 1 ) ) && write_verify( pawn.object + changed, next_changed );
			if ( !written )
			{
				if ( const auto state = glove_states.find( pawn.object ); state != glove_states.end( ) && restore_gloves( state->second ) ) glove_states.erase( state );
			}
			else if ( const auto state = glove_states.find( pawn.object ); state != glove_states.end( ) )
			{
				memory::call<void>( glove_attributes().invalidate, item );
				if ( const auto refresh = glove_pawn_refresh( pawn.object ) ) memory::call<void>( refresh, pawn.object, 1 );
				update_glove_bodygroups( pawn.object );
				state->second.applied_definition = selected->first;
				state->second.applied_skin = selected->second;
			}
		}

		void apply_world_gloves( const velocity::game::entity_view& entities, const entity_record& pawn )
		{
			if ( !configured_glove( ) && glove_states.empty( ) ) return;
			static std::uintptr_t module_base{};
			static std::uintptr_t gloves_vtable{};
			const auto client = memory::find_module( "libclient.so" );
			const auto base = client ? client->base : 0;
			if ( base != module_base )
			{
				module_base = base;
				gloves_vtable = base ? memory::find_vtable_by_rtti( base, "C_WorldModelGloves" ) : 0;
			}
			if ( !gloves_vtable ) return;
			const auto owner_offset = combat_offset( { "C_BaseEntity", "m_hOwnerEntity" } );
			for ( const auto& entity : entities.records( ) )
			{
				if ( memory::safe_read<std::uintptr_t>( entity.object ).value_or( 0 ) != gloves_vtable ||
					memory::safe_read<std::uint32_t>( entity.object + owner_offset ).value_or( 0xffffffffu ) != pawn.handle ) continue;
				( void )apply( entity );
			}
		}

		void diagnostic_once( const char* message )
		{
			const auto now = std::chrono::steady_clock::now( );
			if ( now < next_diagnostic ) return;
			next_diagnostic = now + std::chrono::seconds( 5 );
			velocity::debug::log( "%s", message );
		}

		void frame_stage( std::uintptr_t self, int stage )
		{
			const auto next = frame_original.load( std::memory_order_acquire );
			if ( !next ) return;
			try {
			if ( stage == 7 ) {
				std::unique_lock lock( changer_mutex, std::try_to_lock );
				if ( lock.owns_lock() && combat_bindings_ready() ) {
					const auto entities = velocity::game::runtime_entities();
					const auto local = velocity::game::latest_local_player();
					const auto local_pawn = entities && local ? entities->by_handle( local->pawn_handle ) : std::nullopt;
					if ( local_pawn && local && !local->alive() ) restore_dead_agent( *local_pawn );
					const auto pawn = local && local->alive() ? local_pawn : std::nullopt;
					if ( pawn && local ) update_agent( *pawn, local->team );
					if ( pawn && ( knife_snapshot || !states.empty( ) ) ) {
						const auto services = memory::safe_read<std::uintptr_t>( pawn->object + combat_offset( { "C_BasePlayerPawn", "m_pWeaponServices" } ) ).value_or( 0 );
						const auto active = services ? memory::safe_read<std::uint32_t>( services + combat_offset( { "CPlayer_WeaponServices", "m_hActiveWeapon" } ) ) : std::nullopt;
						const auto weapon = active && entities ? entities->by_handle( *active ) : std::nullopt;
						if ( weapon && memory::safe_read<std::uint32_t>( weapon->object + combat_offset( { "C_BaseEntity", "m_hOwnerEntity" } ) ) == pawn->handle ) {
							const auto view = item_view( weapon->object );
							const auto definition = view ? memory::safe_read<std::int16_t>( *view + combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } ) ) : std::nullopt;
							const auto* current = definition ? g_econ_item_system.find_def( *definition ) : nullptr;
							if ( current && current->category == econ_item_system::item_category::knife ) {
								if ( knife_snapshot ) {
									const skin_selection selected{ knife_snapshot->definition, knife_snapshot->skin };
									if ( apply( *weapon, &selected ) ) update_hud_mesh( *entities, *pawn, *weapon );
								} else if ( const auto state = states.find( weapon->object ); state != states.end() && state->second.original_subclass && restore( state->second ) ) {
									states.erase( state );
									update_hud_mesh( *entities, *pawn, *weapon );
								}
							}
						}
					}
				}
			}
			} catch ( const std::exception& error ) {
				velocity::debug::log( "[skinchanger] frame-stage error: %s", error.what() );
			} catch ( ... ) {
				velocity::debug::log( "[skinchanger] frame-stage error: unknown exception" );
			}
			memory::call<void>( next, self, stage );
#if defined(VELOCITY_DEVELOPMENT)
			if ( stage == 7 ) {
				try {
					std::unique_lock lock( changer_mutex, std::try_to_lock );
					if ( lock.owns_lock() ) sample_agent_pose_after_stage();
				} catch ( const std::exception& error ) {
					velocity::debug::log( "[skinchanger] pose-sample error: %s", error.what() );
				} catch ( ... ) {
					velocity::debug::log( "[skinchanger] pose-sample error: unknown exception" );
				}
			}
#endif
		}

		void ensure_frame_hook()
		{
			static auto* hook = new hooking::vtable;
			if ( hook->active() ) return;
			const auto module = memory::find_module( "libclient.so" );
			if ( !module ) return;
			const auto object = memory::get_module_interface( "libclient.so:Source2Client002" );
			const auto table = memory::find_vtable_by_rtti( module->base, "CSource2Client" );
			const auto methods = memory::find_patterns( *module, "55 48 89 e5 41 56 41 55 41 54 49 89 fc 53 89 f3 48 83 ec 10 48 8b bf ? ? ? ? 48 85 ff 74 ? e8 ? ? ? ?" );
			if ( !object || !table || memory::safe_read<std::uintptr_t>( object ) != table || methods.size() != 1 ) return;
			const auto loaded = memory::loaded_modules();
			const auto executable = [&]( std::uintptr_t address ) {
				for ( const auto& mod : loaded ) for ( const auto& segment : mod.segments )
					if ( segment.executable && address >= segment.begin && address < segment.end ) return true;
				return false;
			};
			std::size_t slot = 512, matches{}, slots{};
			for ( ; slots < 512; ++slots ) {
				const auto entry = memory::safe_read<std::uintptr_t>( table + slots * sizeof( std::uintptr_t ) );
				if ( !entry || !executable( *entry ) ) break;
				if ( *entry == methods[0] ) { slot = slots; ++matches; }
			}
			if ( matches != 1 || slots == 512 || slot >= slots ) return;
			std::array<std::byte, 256> bytes{};
			if ( !memory::copy_read( methods[0], bytes.data(), bytes.size() ) || !memory::resolve_in_bytes( bytes, "83 eb 03 48 8b 07 ff 90 ? ? ? ? 88 05 ? ? ? ? 83 fb 09", methods[0] ) ) return;
			frame_original.store( methods[0], std::memory_order_release );
			if ( !hook->attach( object, slots ) || !hook->replace( slot, reinterpret_cast<std::uintptr_t>( &frame_stage ) ) ) {
				( void )hook->reset();
				frame_original.store( 0, std::memory_order_release );
				return;
			}
			velocity::debug::log( "[skinchanger] frame-stage callback attached slot=%zu", slot );
		}
	}

	void update_runtime( )
	{
		std::lock_guard lock( changer_mutex );
		if ( !combat_bindings_ready( ) )
		{
			if ( !settings::g_changer.skins.data.empty( ) )
				diagnostic_once( "[skinchanger] waiting for runtime bindings" );
			return;
		}
		const auto& agent_settings = settings::g_changer.agents;
		const bool wants_agent = agent_settings.ct_custom.value || agent_settings.t_custom.value || agent_settings.ct_def || agent_settings.t_def;
		if ( wants_agent && !g_econ_item_system.initialize() ) return;
		agent_snapshot = {};
		agent_snapshot.ct_custom = agent_settings.ct_custom.value;
		agent_snapshot.t_custom = agent_settings.t_custom.value;
		const auto agent_path = [&]( std::int16_t definition, int team ) -> std::string {
			const auto* def = definition ? g_econ_item_system.find_def( definition ) : nullptr;
			if ( !def || def->category != econ_item_system::item_category::agent || ( def->team() != 0 && def->team() != team ) ) return {};
			return def->model_player;
		};
		const bool custom_player_override = settings::g_changer.custom_player_model_override.value &&
											!settings::g_changer.custom_player_model_path.value.empty( );
		if ( custom_player_override )
		{
			agent_snapshot.ct = settings::g_changer.custom_player_model_path.value;
			agent_snapshot.t = settings::g_changer.custom_player_model_path.value;
			agent_snapshot.ct_custom = true;
			agent_snapshot.t_custom = true;
			agent_snapshot.ct_pending = false;
			agent_snapshot.t_pending = false;
			ensure_frame_hook( );
		}
		else if ( wants_agent ) {
			const auto selection = [&]( int team, bool custom, const std::string& path, std::int16_t def,
				std::string& target, bool& pending ) {
				if ( !custom ) { target = agent_path( def, team ); return; }
				if ( path.empty() ) return;
				const auto result = custom_agent::check( path, default_agent_path( team ) );
				pending = result == custom_agent::validation::pending;
				if ( result == custom_agent::validation::valid ) target = path;
				else if ( !pending ) diagnostic_once( "[agentchanger] custom model unavailable or incompatible with player skeleton" );
			};
			selection( 3, agent_settings.ct_custom.value, agent_settings.ct_model, agent_settings.ct_def, agent_snapshot.ct, agent_snapshot.ct_pending );
			selection( 2, agent_settings.t_custom.value, agent_settings.t_model, agent_settings.t_def, agent_snapshot.t, agent_snapshot.t_pending );
			ensure_frame_hook();
			if ( !frame_original.load( std::memory_order_acquire ) ) diagnostic_once( "[agentchanger] frame-stage binding unavailable" );
		}
		g_lobby.publish( agent_snapshot.ct, agent_snapshot.t );

		// Custom weapon .vmdl override on active local weapon via verified ResourceSystem precache + SetModel.
		if ( settings::g_changer.custom_weapon_model_enabled.value &&
			 !settings::g_changer.custom_weapon_model_path.value.empty( ) )
		{
			const auto entities = velocity::game::runtime_entities( );
			const auto local = velocity::game::latest_local_player( );
			const auto pawn = ( entities && local && local->alive( ) ) ? entities->by_handle( local->pawn_handle ) : std::nullopt;
			const auto services = pawn ? memory::safe_read<std::uintptr_t>( pawn->object +
				combat_offset( { "C_BasePlayerPawn", "m_pWeaponServices" } ) ).value_or( 0 ) : 0;
			const auto active_h = services ? memory::safe_read<std::uint32_t>( services +
				combat_offset( { "CPlayer_WeaponServices", "m_hActiveWeapon" } ) ) : std::nullopt;
			const auto active_wpn = ( active_h && entities ) ? entities->by_handle( *active_h ) : std::nullopt;
			if ( active_wpn )
			{
				const auto& native = knife_model( );
				const auto desired = custom_model_resource( settings::g_changer.custom_weapon_model_path.value );
				const auto cur = knife_scene_model( active_wpn->object );
				if ( native.model_set && desired && memory::safe_read<std::uintptr_t>( desired ).value_or( 0 ) &&
					 ( !cur || cur->second != desired ) )
				{
					memory::call<void>( native.model_set, active_wpn->object, desired );
				}
			}
		}
		if ( settings::g_changer.skins.data.empty( ) )
		{
			knife_snapshot.reset();
			if ( states.empty( ) && glove_states.empty( ) ) return;
			const auto entities = velocity::game::runtime_entities( );
			if ( !entities ) return;
			const auto local = velocity::game::latest_local_player( );
			const auto pawn = local && local->alive( ) ? entities->by_handle( local->pawn_handle ) : std::nullopt;
			const auto services = pawn ? memory::safe_read<std::uintptr_t>( pawn->object +
				combat_offset( { "C_BasePlayerPawn", "m_pWeaponServices" } ) ).value_or( 0 ) : 0;
			const auto active = services ? memory::safe_read<std::uint32_t>( services +
				combat_offset( { "CPlayer_WeaponServices", "m_hActiveWeapon" } ) ) : std::nullopt;
			{
				for ( auto it = states.begin(); it != states.end(); ) {
					const auto& state = it->second;
					if ( state.original_subclass ) { ++it; continue; }
					const auto current = entities->by_handle( state.handle );
					if ( !current || current->object != state.object || current->identity != state.identity ) { it = states.erase( it ); continue; }
					if ( !restore( state ) ) { ++it; continue; }
					if ( pawn && active == state.handle ) update_hud_mesh( *entities, *pawn, *current );
					it = states.erase( it );
				}
				for ( auto it = glove_states.begin(); it != glove_states.end(); ) {
					const auto& state = it->second;
					const auto current = entities->by_handle( state.handle );
					if ( !current || current->object != state.pawn || current->identity != state.identity || restore_gloves( state ) ) it = glove_states.erase( it );
					else ++it;
				}
			}
			return;
		}
		static auto next_update = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now( );
		if ( now < next_update ) return;
		next_update = now + std::chrono::milliseconds( 50 );
		// A saved profile can be active before the skins tab has ever opened.
		if ( !g_econ_item_system.initialize( ) ) return;
		knife_snapshot.reset();
		for ( const auto& [ definition, skin ] : settings::g_changer.skins.data ) {
			const auto* def = g_econ_item_system.find_def( definition );
			if ( def && def->category == econ_item_system::item_category::knife && skin.paint_kit_id > 0 ) {
				if ( knife_snapshot ) { knife_snapshot.reset(); break; }
				knife_snapshot = knife_choice{ definition, skin };
			}
		}
		if ( knife_snapshot ) {
			ensure_frame_hook();
			if ( !frame_original.load( std::memory_order_acquire ) ) diagnostic_once( "[skinchanger] frame-stage binding unavailable; knife change skipped" );
		}
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		if ( !local || !local->alive( ) || !entities ) return;
		// Remove stale snapshots and undo disabled skins even when their weapons
		// are no longer active. Never restore into a reused entity slot.
		std::vector<std::uint32_t> restored_handles;
		for ( auto it = states.begin( ); it != states.end( ); )
		{
			if ( it->second.original_subclass ) { ++it; continue; }
			const auto current = entities->by_handle( it->second.handle );
			if ( !current || current->object != it->second.object || current->identity != it->second.identity )
			{
				it = states.erase( it );
				continue;
			}
			const auto* original = g_econ_item_system.find_def( it->second.original_definition );
			const auto* selection = configured_skin( it->second.original_definition, original );
			if ( !selection || selection->second.paint_kit_id <= 0 )
			{
				if ( !restore( it->second ) ) { ++it; continue; }
				restored_handles.push_back( it->second.handle );
				it = states.erase( it );
				continue;
			}
			++it;
		}
		const auto pawn = entities->by_handle( local->pawn_handle );
		if ( !pawn ) return;
		apply_gloves( *pawn );
		apply_world_gloves( *entities, *pawn );
		const auto services_offset = combat_offset( { "C_BasePlayerPawn", "m_pWeaponServices" } );
		const auto active_offset = combat_offset( { "CPlayer_WeaponServices", "m_hActiveWeapon" } );
		const auto owner_offset = combat_offset( { "C_BaseEntity", "m_hOwnerEntity" } );
		if ( !services_offset || !active_offset || !owner_offset ) return;
		const auto services = memory::safe_read<std::uintptr_t>( pawn->object + services_offset ).value_or( 0 );
		if ( !services ) return;
		// m_hMyWeapons is a CUtlVector on current Linux builds; walking it as a
		// flat handle array would be an unverified layout assumption. Reapply the
		// selected item when it becomes active instead, which keeps the write path
		// fail-closed and still covers every weapon during normal switching.
		const auto handle = memory::safe_read<std::uint32_t>( services + active_offset ).value_or( 0xffffffffu );
		if ( handle < 0xfffffffe )
		{
			const auto weapon = entities->by_handle( handle );
			if ( !weapon )
				diagnostic_once( "[skinchanger] active weapon handle did not resolve" );
			else if ( memory::safe_read<std::uint32_t>( weapon->object + owner_offset ) != pawn->handle )
				diagnostic_once( "[skinchanger] active weapon owner did not match local pawn" );
			else if ( const auto item = item_view( weapon->object ); item && [&] {
				const auto def = memory::safe_read<std::int16_t>( *item + combat_offset( { "C_EconItemView", "m_iItemDefinitionIndex" } ) );
				const auto* data = def ? g_econ_item_system.find_def( *def ) : nullptr;
				return data && data->category == econ_item_system::item_category::knife;
			}() ) { }
			else if ( !apply( *weapon ) )
				diagnostic_once( "[skinchanger] active weapon application failed validation or write" );
			else if ( states.contains( weapon->object ) ||
					  std::find( restored_handles.begin(), restored_handles.end(), handle ) != restored_handles.end() )
				update_hud_mesh( *entities, *pawn, *weapon );
		}
		if ( states.size( ) > 128 )
		{
			for ( auto it = states.begin(); it != states.end(); ) {
				const auto& state = it->second;
				if ( state.original_subclass ) { ++it; continue; }
				const auto current = entities->by_handle( state.handle );
				if ( !current || current->object != state.object || current->identity != state.identity || restore( state ) ) it = states.erase( it );
				else ++it;
			}
			for ( auto it = glove_states.begin(); it != glove_states.end(); ) {
				const auto& state = it->second;
				const auto current = entities->by_handle( state.handle );
				if ( !current || current->object != state.pawn || current->identity != state.identity || restore_gloves( state ) ) it = glove_states.erase( it );
				else ++it;
			}
			diagnostic_once( "[skinchanger] state cache cleared after entity churn" );
		}
	}
}
