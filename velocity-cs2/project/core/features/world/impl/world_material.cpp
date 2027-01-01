#include <core/features/world/world_material.hpp>
#include <core/features/world/world_material_logic.hpp>
#include <core/settings.hpp>
#include <core/systems/convars.hpp>
#include <core/systems/materials.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace features::world {
	namespace {
		using draw_aggregate_fn = void ( * )( std::uintptr_t, std::uintptr_t,
			features::esp::detail::mesh_primitive*, int, std::uintptr_t, std::uintptr_t, std::uintptr_t );

		std::atomic<bool> g_active{ false };
		std::atomic<draw_aggregate_fn> g_native_aggregate_draw{ nullptr };
		detail::material_lookup_table<16384, 64, 4096> g_table;

		void hk_aggregate_draw_array( std::uintptr_t descriptor, std::uintptr_t context,
			features::esp::detail::mesh_primitive* primitives, int count,
			std::uintptr_t view, std::uintptr_t layer, std::uintptr_t statistics )
		{
			const auto next = g_native_aggregate_draw.load( std::memory_order_acquire );
			if ( !next ) return;
			world_material_swap_guard guard( primitives, count );
			next( descriptor, context, primitives, count, view, layer, statistics );
		}

		bool attach_aggregate_draw_array( )
		{
			const auto scene = memory::find_module( "libscenesystem.so" );
			if ( !scene ) return false;
			const auto table = memory::find_vtable_by_rtti( scene->base, "CAggregateSceneObjectDesc" );
			// Verified against installed libscenesystem.so Build ID 5dff83e5664b1103ede30dbbd39cd28201b2f09c:
			// CAggregateSceneObjectDesc::DrawArray is vtable slot 1 (7-arg System V ABI, primitive stride 0x70).
			const auto target = memory::resolve_in_module( *scene,
				"55 48 89 e5 41 57 41 56 41 55 41 54 4c 63 e1 53 48 81 ec ? ? ? ? 48 89 bd ? ? ? ? 48 8b 45 10" );
			if ( !table || !target ) return false;
			const auto slot = table + sizeof( std::uintptr_t );
			if ( memory::safe_read<std::uintptr_t>( slot ).value_or( 0 ) != target ) return false;

			// Confirm primitive stride 0x70 (imul r12, r12, 0x70) inside function prologue region.
			std::array<std::byte, 0x120> code{ };
			if ( !memory::copy_read( target, code.data( ), code.size( ) ) ||
				 !memory::resolve_in_bytes( code, "4d 6b e4 70", target ) )
			{
				return false;
			}

			static auto* hook = new hooking::dispatch;
			g_native_aggregate_draw.store( reinterpret_cast<draw_aggregate_fn>( target ), std::memory_order_release );
			if ( hook->active( ) ) return true;
			const bool ok = hook->install_readonly( *scene, slot - scene->base, target,
				reinterpret_cast<std::uintptr_t>( &hk_aggregate_draw_array ) );
			if ( ok )
			{
				velocity::debug::log( "[worldmat] attached CAggregateSceneObjectDesc::DrawArray slot=1 target=%#zx",
					target - scene->base );
			}
			return ok;
		}

		struct world_config_snapshot {
			bool enabled{ false };
			detail::world_material_mode mode{ detail::world_material_mode::remap };
			detail::surface_override wall{ };
			detail::surface_override floor{ };
			std::array<float, 3> override_rgb{ 1.f, 1.f, 1.f };
			std::uint64_t hash{ 0 };
		};

		std::uint64_t hash_bytes( std::uint64_t seed, const void* data, std::size_t len ) noexcept
		{
			const auto* p = static_cast<const std::uint8_t*>( data );
			for ( std::size_t i = 0; i < len; ++i )
			{
				seed ^= p[ i ];
				seed *= 1099511628211ull;
			}
			return seed;
		}

		world_config_snapshot read_world_config( )
		{
			world_config_snapshot cfg{ };
			const auto& sc = settings::g_world.m_scene;
			cfg.enabled = sc.world_material_enabled.value;
			const int raw_mode = std::clamp( sc.world_material_mode.value, 0, 2 );
			cfg.mode = static_cast<detail::world_material_mode>( raw_mode );

			const auto quant = []( float v ) -> std::uint8_t {
				return static_cast<std::uint8_t>( std::clamp( v, 0.f, 1.f ) * 255.f + 0.5f );
			};
			const auto quant_scale = []( float s ) -> int {
				const float clamped = std::clamp( std::isfinite( s ) ? s : 1.f, 0.125f, 8.f );
				return static_cast<int>( std::lround( clamped * 16.f ) );
			};

			const auto& ov_col = sc.world_override_color.value;
			cfg.override_rgb = { ov_col.r / 255.f, ov_col.g / 255.f, ov_col.b / 255.f };

			if ( cfg.mode == detail::world_material_mode::remap )
			{
				const int wi = std::clamp( sc.world_wall_preset.value, 0, int( detail::k_presets.size( ) ) - 1 );
				const int fi = std::clamp( sc.world_floor_preset.value, 0, int( detail::k_presets.size( ) ) - 1 );
				const auto& wp = detail::k_presets[ wi ];
				const auto& fp = detail::k_presets[ fi ];
				if ( wp.color_vtex && wp.normal_vtex )
				{
					const auto& c = sc.world_wall_tint.value;
					cfg.wall = {
						true, wp.color_vtex, wp.normal_vtex,
						{ c.r / 255.f, c.g / 255.f, c.b / 255.f },
						float( quant_scale( sc.world_wall_scale.value ) ) / 16.f,
						wp.flat_surface, wp.metallic_surface
					};
				}
				if ( fp.color_vtex && fp.normal_vtex )
				{
					const auto& c = sc.world_floor_tint.value;
					cfg.floor = {
						true, fp.color_vtex, fp.normal_vtex,
						{ c.r / 255.f, c.g / 255.f, c.b / 255.f },
						float( quant_scale( sc.world_floor_scale.value ) ) / 16.f,
						fp.flat_surface, fp.metallic_surface
					};
				}
			}
			else
			{
				const bool metallic = ( cfg.mode == detail::world_material_mode::metallic );
				const detail::surface_override ov{
					true,
					detail::k_default_white,
					metallic ? detail::k_default_normal_metallic : detail::k_default_normal_flat,
					cfg.override_rgb,
					1.f,
					!metallic,
					metallic
				};
				cfg.wall = ov;
				cfg.floor = ov;
			}

			if ( !cfg.wall.enabled && !cfg.floor.enabled )
			{
				cfg.enabled = false;
			}

			std::uint64_t h = 14695981039346656037ull;
			const int m = static_cast<int>( cfg.mode );
			h = hash_bytes( h, &cfg.enabled, sizeof( cfg.enabled ) );
			h = hash_bytes( h, &m, sizeof( m ) );
			auto hash_ov = [ & ]( const detail::surface_override& ov ) {
				h = hash_bytes( h, &ov.enabled, sizeof( ov.enabled ) );
				if ( !ov.enabled ) return;
				const std::uint8_t rgb[ 3 ]{ quant( ov.tint[ 0 ] ), quant( ov.tint[ 1 ] ), quant( ov.tint[ 2 ] ) };
				const int qs = quant_scale( ov.scale );
				h = hash_bytes( h, rgb, sizeof( rgb ) );
				h = hash_bytes( h, &qs, sizeof( qs ) );
				h = hash_bytes( h, &ov.flat_surface, sizeof( ov.flat_surface ) );
				h = hash_bytes( h, &ov.metallic_surface, sizeof( ov.metallic_surface ) );
				if ( ov.color_vtex ) h = hash_bytes( h, ov.color_vtex, std::strlen( ov.color_vtex ) );
				if ( ov.normal_vtex ) h = hash_bytes( h, ov.normal_vtex, std::strlen( ov.normal_vtex ) );
			};
			hash_ov( cfg.wall );
			hash_ov( cfg.floor );
			cfg.hash = h;
			return cfg;
		}

		struct inspected_material {
			detail::surface_class surface{ detail::surface_class::skip };
			detail::shader_family family{ detail::shader_family::unsupported };
			std::string shader_name;
			std::string material_name;
			std::vector<detail::captured_param> params;
		};

		bool is_valid_vtex_path( std::string_view p ) noexcept
		{
			if ( p.size( ) < 6 || p.size( ) >= 240 ) return false;
			if ( p.find( ".vtex" ) == std::string_view::npos ) return false;
			for ( unsigned char c : p )
			{
				if ( c < 0x20 || c > 0x7e || c == '"' || c == '\\' ) return false;
			}
			return true;
		}

		inspected_material inspect_material( std::uintptr_t material, std::uintptr_t expected_vtable )
		{
			inspected_material out{ };
			if ( !material || !expected_vtable ) return out;
			if ( memory::safe_read<std::uintptr_t>( material ).value_or( 0 ) != expected_vtable ) return out;

			// CMaterial2::GetName is vfunc 0 (verified in libmaterialsystem2.so at 0xa5950: reads [rdi+0x10]).
			const auto raw_name_ptr = memory::safe_read<std::uintptr_t>( material + 0x10 ).value_or( 0 );
			if ( raw_name_ptr < 0x10000 ) return out;
			out.material_name = memory::read_string( raw_name_ptr, 255 );
			if ( out.material_name.empty( ) ) return out;

			const auto count = memory::safe_read<std::int32_t>( material + detail::k_material_param_count_offset ).value_or( -1 );
			const auto params_ptr = memory::safe_read<std::uintptr_t>( material + detail::k_material_params_offset ).value_or( 0 );
			if ( count < 0 || count > 2048 || ( count > 0 && params_ptr < 0x10000 ) ) return out;

			std::vector<std::string> active_flag_storage;
			out.params.reserve( static_cast<std::size_t>( std::min( count, 128 ) ) );

			for ( int i = 0; i < count; ++i )
			{
				const std::uintptr_t entry = params_ptr + static_cast<std::size_t>( i ) * detail::k_material_param_stride;
				const auto name_ptr = memory::safe_read<std::uintptr_t>( entry + detail::k_param_name_offset ).value_or( 0 );
				if ( name_ptr < 0x10000 ) continue;
				std::string pname = memory::read_string( name_ptr, 128 );
				if ( pname.empty( ) ) continue;

				if ( pname == "shader" || pname == "Shader" )
				{
					const auto sp = memory::safe_read<std::uintptr_t>( entry + detail::k_param_string_offset ).value_or( 0 );
					if ( sp >= 0x10000 )
					{
						out.shader_name = memory::read_string( sp, 128 );
					}
					continue;
				}

				const auto flags = memory::safe_read<std::uint8_t>( entry + detail::k_param_flags_offset ).value_or( 0 );
				detail::captured_param cap{ };
				cap.name = std::move( pname );

				if ( cap.name.starts_with( "g_t" ) && ( flags & 1u ) )
				{
					const auto binding = memory::safe_read<std::uintptr_t>( entry + detail::k_param_binding_offset ).value_or( 0 );
					if ( binding < 0x10000 ) continue;
					const auto holder = memory::safe_read<std::uintptr_t>( binding + 0x08 ).value_or( 0 );
					if ( holder < 0x10000 ) continue;
					const auto tex_ptr = memory::safe_read<std::uintptr_t>( holder ).value_or( 0 );
					if ( tex_ptr < 0x10000 ) continue;
					std::string tex = memory::read_string( tex_ptr, 255 );
					if ( !is_valid_vtex_path( tex ) ) continue;
					cap.kind = detail::captured_param_kind::resource;
					cap.str_val = std::move( tex );
					out.params.push_back( std::move( cap ) );
				}
				else if ( cap.name.starts_with( "F_" ) || cap.name.starts_with( "g_n" ) || cap.name.starts_with( "g_b" ) )
				{
					const auto f0 = memory::safe_read<float>( entry + detail::k_param_value_offset );
					int iv = 0;
					if ( !f0 || !detail::decode_param_int( *f0, iv ) ) continue;
					if ( cap.name.starts_with( "F_" ) && iv != 0 )
					{
						active_flag_storage.push_back( cap.name );
					}
					cap.kind = cap.name.starts_with( "g_b" ) ? detail::captured_param_kind::boolean : detail::captured_param_kind::integer;
					cap.int_val = iv;
					out.params.push_back( std::move( cap ) );
				}
				else if ( cap.name.starts_with( "g_f" ) )
				{
					const auto f0 = memory::safe_read<float>( entry + detail::k_param_value_offset );
					if ( !f0 || !std::isfinite( *f0 ) ) continue;
					cap.kind = detail::captured_param_kind::floating;
					cap.vec[ 0 ] = *f0;
					out.params.push_back( std::move( cap ) );
				}
				else if ( cap.name.starts_with( "g_v" ) )
				{
					const auto v4 = memory::safe_read<std::array<float, 4>>( entry + detail::k_param_value_offset );
					if ( !v4 ) continue;
					cap.kind = detail::captured_param_kind::vector4;
					cap.vec = *v4;
					out.params.push_back( std::move( cap ) );
				}
			}

			// Fallback: scan params for any .vfx shader string if not literally named "shader".
			if ( out.shader_name.empty( ) && count > 0 )
			{
				const int scan_limit = std::min( count, 64 );
				for ( int i = 0; i < scan_limit; ++i )
				{
					const auto entry = params_ptr + static_cast<std::size_t>( i ) * detail::k_material_param_stride;
					const auto sp = memory::safe_read<std::uintptr_t>( entry + detail::k_param_string_offset ).value_or( 0 );
					if ( sp >= 0x10000 )
					{
						const auto s = memory::read_string( sp, 128 );
						if ( s.ends_with( ".vfx" ) )
						{
							out.shader_name = s;
							break;
						}
					}
				}
			}

			out.family = detail::detect_shader_family( out.shader_name );
			std::vector<std::string_view> flag_views;
			flag_views.reserve( active_flag_storage.size( ) );
			for ( const auto& f : active_flag_storage ) flag_views.push_back( f );
			out.surface = detail::classify_world_surface( out.material_name, flag_views, out.family );
			return out;
		}

		struct world_material_state {
			bool hook_attached{ false };
			std::chrono::steady_clock::time_point next_hook_retry{ };
			std::uint64_t session_id{ 0 };
			std::uint64_t active_config_hash{ 0 };
			std::uint64_t pending_config_hash{ 0 };
			std::chrono::steady_clock::time_point pending_config_since{ };
			std::uint32_t config_gen{ 0 };
			std::uint32_t build_seq{ 0 };
			std::chrono::steady_clock::time_point burst_until{ };
			std::unordered_set<std::string> preloaded_textures;
			std::vector<const char*> pending_textures;
			std::vector<std::uintptr_t> pending_build_queue;
			std::unordered_set<std::uintptr_t> pending_build_set;
			std::unordered_map<std::uintptr_t, inspected_material> inspected_cache;
			// Cache built runtime materials by (original_ptr ^ hash) so switching back
			// to a previous preset/color reuses the existing CMaterial2 instead of
			// leaking new CreateMaterial allocations into CS2's resource pool.
			std::unordered_map<std::uint64_t, std::uintptr_t> built_cache;
			std::uintptr_t global_override_mat{ 0 };
			std::uint64_t global_override_hash{ 0 };
			std::uintptr_t wall_metallic_mat{ 0 };
			std::uint64_t wall_metallic_hash{ 0 };
			std::uintptr_t floor_metallic_mat{ 0 };
			std::uint64_t floor_metallic_hash{ 0 };
		};

		world_material_state& state( )
		{
			static world_material_state s = [ ] {
				world_material_state init{ };
				init.session_id = static_cast<std::uint64_t>(
					std::chrono::steady_clock::now( ).time_since_epoch( ).count( ) ) & 0xffffffffull;
				return init;
			}( );
			return s;
		}

		void enqueue_required_textures( world_material_state& st, const world_config_snapshot& cfg )
		{
			st.pending_textures.clear( );
			auto want = [ & ]( const char* tex ) {
				if ( !tex || !*tex ) return;
				if ( st.preloaded_textures.contains( tex ) ) return;
				if ( std::ranges::find_if( st.pending_textures, [ & ]( const char* p ) {
						 return std::strcmp( p, tex ) == 0;
					 } ) == st.pending_textures.end( ) )
				{
					st.pending_textures.push_back( tex );
				}
			};
			want( detail::k_default_ao );
			if ( cfg.mode != detail::world_material_mode::remap )
			{
				want( detail::k_default_white );
				want( detail::k_default_normal_metallic );
				want( detail::k_default_roughness_gloss );
			}
			if ( cfg.wall.enabled )
			{
				want( cfg.wall.color_vtex );
				want( cfg.wall.normal_vtex );
				if ( cfg.wall.metallic_surface || cfg.wall.flat_surface )
				{
					want( detail::k_default_normal_metallic );
					want( detail::k_default_roughness_gloss );
				}
			}
			if ( cfg.floor.enabled )
			{
				want( cfg.floor.color_vtex );
				want( cfg.floor.normal_vtex );
				if ( cfg.floor.metallic_surface || cfg.floor.flat_surface )
				{
					want( detail::k_default_normal_metallic );
					want( detail::k_default_roughness_gloss );
				}
			}
		}
	} // namespace

	bool world_materials_active( ) noexcept
	{
		return g_active.load( std::memory_order_acquire );
	}

	std::uintptr_t lookup_world_material( std::uintptr_t original ) noexcept
	{
		return g_table.lookup_or_discover( original );
	}

	std::span<const char* const> world_material_preset_names( ) noexcept
	{
		return detail::k_preset_labels;
	}

	void poll_world_materials( )
	{
		const auto cfg = read_world_config( );
		auto& st = state( );
		velocity::game::apply_world_material_texture_convars( cfg.enabled );

		if ( !cfg.enabled )
		{
			g_active.store( false, std::memory_order_release );
			return;
		}

		const auto now = std::chrono::steady_clock::now( );
		if ( !st.hook_attached )
		{
			if ( now < st.next_hook_retry ) return;
			st.next_hook_retry = now + std::chrono::seconds( 1 );
			st.hook_attached = attach_aggregate_draw_array( );
			if ( !st.hook_attached ) return;
		}

		const auto mat_vtable = systems::materials::material_vtable( );
		if ( !mat_vtable ) return;

		// Debounce continuous slider/color-picker drags (180ms) after the initial build
		// so dragging a color or scale slider doesn't spam hundreds of CreateMaterial
		// calls and starve CS2's texture streaming pool.
		if ( cfg.hash != st.active_config_hash )
		{
			if ( cfg.hash != st.pending_config_hash )
			{
				st.pending_config_hash = cfg.hash;
				st.pending_config_since = now;
			}
			const bool ready_to_commit = ( st.active_config_hash == 0 ) ||
				( now - st.pending_config_since >= std::chrono::milliseconds( 180 ) );
			if ( ready_to_commit )
			{
				st.active_config_hash = cfg.hash;
				++st.config_gen;
				st.burst_until = now + std::chrono::seconds( 3 );
				g_table.clear_replacements( );
				st.pending_build_queue.clear( );
				st.pending_build_set.clear( );
				enqueue_required_textures( st, cfg );
				st.global_override_mat = 0;
				st.global_override_hash = 0;
				st.wall_metallic_mat = 0;
				st.wall_metallic_hash = 0;
				st.floor_metallic_mat = 0;
				st.floor_metallic_hash = 0;

				for ( const auto& [ ptr, info ] : st.inspected_cache )
				{
					if ( info.surface != detail::surface_class::skip )
					{
						st.pending_build_queue.push_back( ptr );
						st.pending_build_set.insert( ptr );
					}
				}
				velocity::debug::log( "[worldmat] config updated gen=%u mode=%d pending_tex=%zu requeued=%zu cache=%zu",
					st.config_gen, int( cfg.mode ), st.pending_textures.size( ),
					st.pending_build_queue.size( ), st.built_cache.size( ) );
			}
			else
			{
				return;
			}
		}
		else
		{
			st.pending_config_hash = cfg.hash;
		}

		g_active.store( true, std::memory_order_release );

		// Always drain render-thread discoveries into our build queue (cheap, no allocations if already known).
		g_table.drain_discovered( [ & ]( std::uintptr_t ptr ) {
			if ( !ptr || g_table.contains( ptr ) ) return;
			if ( st.pending_build_set.insert( ptr ).second )
			{
				st.pending_build_queue.push_back( ptr );
			}
		} );

		// Trap #3: preload at most 1 required .vtex texture per frame before building any materials.
		if ( !st.pending_textures.empty( ) )
		{
			const char* tex = st.pending_textures.back( );
			st.pending_textures.pop_back( );
			const bool loaded = systems::materials::precache_texture( tex );
			if ( loaded )
			{
				st.preloaded_textures.emplace( tex );
			}
			else
			{
				// Record anyway after logging so a single missing texture cannot stall forever.
				velocity::debug::log( "[worldmat] precache failed for %s", tex );
				st.preloaded_textures.emplace( tex );
			}
			return;
		}

		// For flat/metallic modes, ensure global csgo_complex.vfx material is built once textures are resident.
		if ( cfg.mode != detail::world_material_mode::remap && st.global_override_hash != st.active_config_hash )
		{
			st.global_override_hash = st.active_config_hash;
			const auto cache_key = hash_bytes( st.active_config_hash, "global", 6 );
			if ( auto cit = st.built_cache.find( cache_key ); cit != st.built_cache.end( ) )
			{
				st.global_override_mat = cit->second;
			}
			else
			{
				const auto kv3 = detail::build_global_override_kv3(
					cfg.mode, cfg.override_rgb[ 0 ], cfg.override_rgb[ 1 ], cfg.override_rgb[ 2 ] );
				char name_buf[ 128 ]{ };
				std::snprintf( name_buf, sizeof( name_buf ), "materials/velocity/wm_global_s%llu_g%u.vmat",
					static_cast<unsigned long long>( st.session_id ), st.config_gen );
				st.global_override_mat = systems::materials::create_runtime_material( name_buf, kv3.c_str( ) );
				if ( st.global_override_mat && st.built_cache.size( ) < 2048 )
				{
					st.built_cache.emplace( cache_key, st.global_override_mat );
				}
			}
		}
		// In remap mode, if wall or floor preset is "plastic" or "metallic", build/reuse a dedicated csgo_complex.vfx material.
		if ( cfg.mode == detail::world_material_mode::remap && cfg.wall.enabled &&
			 ( cfg.wall.metallic_surface || cfg.wall.flat_surface ) &&
			 st.wall_metallic_hash != st.active_config_hash )
		{
			st.wall_metallic_hash = st.active_config_hash;
			const auto cache_key = hash_bytes( st.active_config_hash, "wspec", 5 );
			if ( auto cit = st.built_cache.find( cache_key ); cit != st.built_cache.end( ) )
			{
				st.wall_metallic_mat = cit->second;
			}
			else
			{
				const auto m = cfg.wall.metallic_surface ? detail::world_material_mode::metallic : detail::world_material_mode::flat;
				const auto kv3 = detail::build_global_override_kv3( m, cfg.wall.tint[ 0 ], cfg.wall.tint[ 1 ], cfg.wall.tint[ 2 ] );
				char name_buf[ 128 ]{ };
				std::snprintf( name_buf, sizeof( name_buf ), "materials/velocity/wm_wspec_s%llu_g%u.vmat",
					static_cast<unsigned long long>( st.session_id ), st.config_gen );
				st.wall_metallic_mat = systems::materials::create_runtime_material( name_buf, kv3.c_str( ) );
				if ( st.wall_metallic_mat && st.built_cache.size( ) < 2048 )
				{
					st.built_cache.emplace( cache_key, st.wall_metallic_mat );
				}
			}
		}
		if ( cfg.mode == detail::world_material_mode::remap && cfg.floor.enabled &&
			 ( cfg.floor.metallic_surface || cfg.floor.flat_surface ) &&
			 st.floor_metallic_hash != st.active_config_hash )
		{
			st.floor_metallic_hash = st.active_config_hash;
			const auto cache_key = hash_bytes( st.active_config_hash, "fspec", 5 );
			if ( auto cit = st.built_cache.find( cache_key ); cit != st.built_cache.end( ) )
			{
				st.floor_metallic_mat = cit->second;
			}
			else
			{
				const auto m = cfg.floor.metallic_surface ? detail::world_material_mode::metallic : detail::world_material_mode::flat;
				const auto kv3 = detail::build_global_override_kv3( m, cfg.floor.tint[ 0 ], cfg.floor.tint[ 1 ], cfg.floor.tint[ 2 ] );
				char name_buf[ 128 ]{ };
				std::snprintf( name_buf, sizeof( name_buf ), "materials/velocity/wm_fspec_s%llu_g%u.vmat",
					static_cast<unsigned long long>( st.session_id ), st.config_gen );
				st.floor_metallic_mat = systems::materials::create_runtime_material( name_buf, kv3.c_str( ) );
				if ( st.floor_metallic_mat && st.built_cache.size( ) < 2048 )
				{
					st.built_cache.emplace( cache_key, st.floor_metallic_mat );
				}
			}
		}

		if ( st.pending_build_queue.empty( ) ) return;

		const auto budget = ( now < st.burst_until )
			? std::chrono::microseconds( 5000 )
			: std::chrono::microseconds( 2000 );
		const auto deadline = now + budget;

		int built_this_frame = 0;
		while ( !st.pending_build_queue.empty( ) && std::chrono::steady_clock::now( ) < deadline && built_this_frame < 16 )
		{
			const std::uintptr_t ptr = st.pending_build_queue.back( );
			st.pending_build_queue.pop_back( );
			st.pending_build_set.erase( ptr );

			// Validate pointer vtable inside libmaterialsystem2.so before reading anything.
			if ( memory::safe_read<std::uintptr_t>( ptr ).value_or( 0 ) != mat_vtable )
			{
				st.inspected_cache.erase( ptr );
				continue;
			}

			auto it = st.inspected_cache.find( ptr );
			if ( it != st.inspected_cache.end( ) )
			{
				const auto raw_name = memory::safe_read<std::uintptr_t>( ptr + 0x10 ).value_or( 0 );
				if ( raw_name < 0x10000 || memory::read_string( raw_name, 255 ) != it->second.material_name )
				{
					st.inspected_cache.erase( it );
					it = st.inspected_cache.end( );
				}
			}
			if ( it == st.inspected_cache.end( ) )
			{
				auto info = inspect_material( ptr, mat_vtable );
				it = st.inspected_cache.emplace( ptr, std::move( info ) ).first;
			}
			const auto& info = it->second;

			if ( info.surface == detail::surface_class::skip )
			{
				static std::uint32_t last_skip_gen = 0;
				static int logged_skips = 0;
				if ( last_skip_gen != st.config_gen )
				{
					last_skip_gen = st.config_gen;
					logged_skips = 0;
				}
				if ( logged_skips < 15 && !info.material_name.empty( ) &&
					 info.material_name.find( "characters/" ) == std::string::npos &&
					 info.material_name.find( "weapons/" ) == std::string::npos &&
					 info.material_name.find( "decal" ) == std::string::npos &&
					 info.material_name.find( "sky" ) == std::string::npos &&
					 info.material_name.find( "compmat_" ) == std::string::npos )
				{
					++logged_skips;
					velocity::debug::log( "[worldmat] skip mat=%s shader=%s fam=%d",
						info.material_name.c_str( ), info.shader_name.c_str( ), int( info.family ) );
				}
				// Record key with replacement = 0 so render threads stop reporting it.
				( void )g_table.insert_or_update( ptr, 0 );
				continue;
			}

			const auto& ov = ( info.surface == detail::surface_class::floor ) ? cfg.floor : cfg.wall;
			if ( !ov.enabled )
			{
				( void )g_table.insert_or_update( ptr, 0 );
				continue;
			}

			std::uintptr_t replacement = 0;
			if ( cfg.mode != detail::world_material_mode::remap && st.global_override_mat )
			{
				// Both plastic and metallic global modes use csgo_complex.vfx directly so all
				// world brushes & static props get proper specular sheen (lightmappedgeneric ignores it).
				replacement = st.global_override_mat;
			}
			else if ( cfg.mode == detail::world_material_mode::remap && ( ov.metallic_surface || ov.flat_surface ) )
			{
				replacement = ( info.surface == detail::surface_class::floor ) ? st.floor_metallic_mat : st.wall_metallic_mat;
			}
			else
			{
				const std::uint64_t mat_key = hash_bytes( st.active_config_hash, &ptr, sizeof( ptr ) );
				if ( auto cit = st.built_cache.find( mat_key ); cit != st.built_cache.end( ) )
				{
					replacement = cit->second;
				}
				else
				{
					const std::string kv3 = detail::build_remapped_kv3( info.family, info.shader_name, info.params, ov );
					if ( !kv3.empty( ) )
					{
						char name_buf[ 160 ]{ };
						std::snprintf( name_buf, sizeof( name_buf ), "materials/velocity/wm_s%llu_g%u_%u.vmat",
							static_cast<unsigned long long>( st.session_id ), st.config_gen, ++st.build_seq );
						replacement = systems::materials::create_runtime_material( name_buf, kv3.c_str( ) );
						if ( replacement && st.built_cache.size( ) < 2048 )
						{
							st.built_cache.emplace( mat_key, replacement );
						}
					}
				}
				if ( !replacement && cfg.mode != detail::world_material_mode::remap && st.global_override_mat )
				{
					replacement = st.global_override_mat;
				}
			}

			( void )g_table.insert_or_update( ptr, replacement );
			++built_this_frame;
		}
	}
} // namespace features::world
