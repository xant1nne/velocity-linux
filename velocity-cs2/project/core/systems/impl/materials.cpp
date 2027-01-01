#include <core/systems/materials.hpp>
#include <core/resources/materials/chams.hpp>
#include <core/resources/materials/skyboxes.hpp>
#include <core/systems/interfaces.hpp>
#include <utilities/addresses/chams_data.hpp>
#include <utilities/addresses/material_data.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/debug_log.hpp>
#include <atomic>
#include <algorithm>
#include <span>
#include <chrono>
#include <dlfcn.h>
#include <string>
#include <optional>
#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <cstdio>
namespace systems::materials {
	namespace {
		std::array<std::atomic<std::uintptr_t>, detail::k_total_count> loaded;
		std::array<std::uintptr_t, detail::k_total_count> bindings;
		std::mutex color_mat_mutex;
		std::unordered_map<std::uint64_t, std::uintptr_t> color_mat_cache;
		std::vector<std::uint64_t> color_mat_pending;
		std::atomic<bool> color_mat_has_pending{};

		std::mutex custom_mat_mutex;
		std::unordered_map<std::string, std::uintptr_t> custom_mat_cache;
		std::vector<std::pair<std::string, std::string>> custom_mat_pending;
		std::atomic<bool> custom_mat_has_pending{};

		[[nodiscard]] std::uint32_t quantize_color( std::uint32_t c ) noexcept
		{
			const std::uint32_t r = ( c & 0xffu ) & ~3u;
			const std::uint32_t g = ( ( c >> 8 ) & 0xffu ) & ~3u;
			const std::uint32_t b = ( ( c >> 16 ) & 0xffu ) & ~3u;
			const std::uint32_t a = ( ( c >> 24 ) & 0xffu ) & ~7u;
			return r | ( g << 8 ) | ( b << 16 ) | ( a << 24 );
		}

		[[nodiscard]] std::string make_ignorez_source( const char* src )
		{
			std::string s( src );
			if ( s.find( "tools_wireframe.vfx" ) != std::string::npos )
			{
				if ( const auto pos = s.find( "F_NO_ZTEST = 0" ); pos != std::string::npos )
					s.replace( pos, 14, "F_NO_ZTEST = 1" );
				return s;
			}
			if ( s.find( "solidcolor.vfx" ) != std::string::npos )
			{
				if ( const auto pos = s.find( "F_DISABLE_Z_WRITE = 0" ); pos != std::string::npos )
					s.replace( pos, 21, "F_IGNOREZ = 1\n\tF_DISABLE_Z_WRITE = 1" );
				return s;
			}
			if ( const auto pos = s.find( "F_DISABLE_Z_BUFFERING = 0" ); pos != std::string::npos )
				s.replace( pos, 25, "F_DISABLE_Z_BUFFERING = 1" );
			if ( const auto pos = s.find( "F_DISABLE_Z_WRITE = 0" ); pos != std::string::npos )
				s.replace( pos, 21, "F_DISABLE_Z_WRITE = 1" );
			if ( s.find( "F_DISABLE_Z_BUFFERING = 1" ) == std::string::npos )
			{
				if ( const auto pos = s.find( "shader = " ); pos != std::string::npos )
				{
					if ( const auto nl = s.find( '\n', pos ); nl != std::string::npos )
						s.insert( nl + 1, "\tF_DISABLE_Z_BUFFERING = 1\n\tF_DISABLE_Z_WRITE = 1\n" );
				}
			}
			return s;
		}
		std::atomic<bool> requested{};
		std::atomic<int> requested_sky{};
		constexpr std::size_t max_skyboxes = 128;
		std::array<std::atomic<std::uintptr_t>, max_skyboxes> sky_bindings;

		struct skybox_catalog {
			std::vector<std::string> custom_names;
			std::vector<std::string> custom_textures;
			std::vector<const char*> names{
				std::begin(resources::skyboxes::names), std::end(resources::skyboxes::names)
			};
		};

		const skybox_catalog& skyboxes()
		{
			static const auto* catalog = [] {
				auto list = std::make_unique<skybox_catalog>();
				const auto client = memory::find_module("libclient.so");
				if ( !client ) return list.release();
				const auto root = std::filesystem::path(client->path).parent_path().parent_path().parent_path();
				const auto directory = root / "materials" / "skybox";
				std::error_code error;
				std::vector<std::string> files;
				for ( std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error) )
				{
					std::error_code status_error;
					if ( !it->is_regular_file(status_error) ) continue;
					const auto filename = it->path().filename().string();
					if ( !filename.ends_with(".vtex_c") || filename.size() <= 7 || filename.size() >= 160 ) continue;
					const auto base = std::string_view(filename).substr(0, filename.size() - 7);
					if ( !std::all_of(base.begin(),base.end(),[](char c) {
						return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
					}) || base.contains("_fog") || base.contains("_lighting") || base.contains("_v1") ) continue;
					files.emplace_back(base);
				}
				std::ranges::sort(files);
				for ( const auto& name : files )
				{
					if ( list->names.size() + list->custom_names.size() == max_skyboxes ) break;
					auto path = "materials/skybox/" + name + ".vtex";
					if ( std::ranges::any_of(resources::skyboxes::textures, [&](const char* known) { return path == known; }) ) continue;
					list->custom_textures.push_back(std::move(path));
					list->custom_names.push_back(name);
					std::ranges::replace(list->custom_names.back(), '_', ' ');
				}
				for ( const auto& name : list->custom_names ) list->names.push_back(name.c_str());
				return list.release();
			}();
			return *catalog;
		}

	}
	void request( ) { requested.store( true, std::memory_order_release ); }
	std::uintptr_t find( int id )
	{
		return id >= 0 && id < int( loaded.size( ) ) ? loaded[ id ].load( std::memory_order_acquire ) : 0;
	}
	std::uintptr_t find_colored( int id, std::uint32_t color )
	{
		if ( id < 0 || id >= int( detail::k_total_count ) ) return 0;
		const std::uint32_t qcol = quantize_color( color );
		const std::uint64_t key = std::uint64_t( qcol ) | ( std::uint64_t( std::uint32_t( id ) ) << 32 );
		{
			std::lock_guard lock( color_mat_mutex );
			if ( const auto it = color_mat_cache.find( key ); it != color_mat_cache.end( ) )
				return it->second;
			if ( color_mat_cache.size( ) < 2048 && color_mat_pending.size( ) < 64 &&
				 std::ranges::find( color_mat_pending, key ) == color_mat_pending.end( ) )
			{
				color_mat_pending.push_back( key );
				color_mat_has_pending.store( true, std::memory_order_release );
			}
		}
		return find( id );
	}
	void request_skybox( int id ) { requested_sky.store( id, std::memory_order_release ); }
	std::span<const char* const> skybox_names() { return skyboxes().names; }

	void request_custom( std::string name, std::string kv3_source )
	{
		if ( name.empty( ) || kv3_source.empty( ) ) return;
		std::lock_guard lock( custom_mat_mutex );
		if ( custom_mat_cache.size( ) >= 256 || custom_mat_pending.size( ) >= 64 ) return;
		custom_mat_pending.emplace_back( std::move( name ), std::move( kv3_source ) );
		custom_mat_has_pending.store( true, std::memory_order_release );
	}

	std::uintptr_t find_custom( std::string_view name )
	{
		std::lock_guard lock( custom_mat_mutex );
		const auto it = custom_mat_cache.find( std::string( name ) );
		return it != custom_mat_cache.end( ) ? it->second : 0;
	}

	std::vector<std::pair<std::string, std::uintptr_t>> snapshot_all( )
	{
		std::vector<std::pair<std::string, std::uintptr_t>> out;
		out.reserve( detail::k_total_count + 16 );
		for ( std::size_t i = 0; i < detail::k_base_count; ++i )
		{
			out.emplace_back( "materials/velocity/" + std::string( detail::names[ i ] ) + ".vmat",
							  loaded[ i ].load( std::memory_order_acquire ) );
			out.emplace_back( "materials/velocity/" + std::string( detail::names[ i ] ) + "_iz.vmat",
							  loaded[ i + detail::k_base_count ].load( std::memory_order_acquire ) );
		}
		std::lock_guard lock( custom_mat_mutex );
		for ( const auto& [ k, ptr ] : custom_mat_cache )
		{
			out.emplace_back( k, ptr );
		}
		return out;
	}

	std::uintptr_t skybox_binding( int id )
	{
		return id > 0 && id < int( sky_bindings.size() ) ? sky_bindings[id].load( std::memory_order_acquire ) : 0;
	}

	namespace {
	struct texture_loader {
		std::uintptr_t system{}, status{}, precache{}, make_name{}, set_type{}, destroy_name{};

		bool load( const char* path ) const
		{
			struct resource_name {
				std::uint32_t length{}, capacity{0xc00000c8};
				std::array<std::byte, 200> storage{};
				std::uintptr_t hash{}, type{};
			} name;
			static_assert(sizeof(name) == 0xe0);
			memory::call<void>(make_name, &name, path);
			const bool typed = memory::call<bool>(set_type, &name, 0x78657476u); // vtex
			if ( typed && memory::call<int>(status, system, &name) != 3 )
				memory::call<void>(precache, system, &name, "");
			const bool loaded = typed && memory::call<int>(status, system, &name) == 3;
			memory::call<void>(destroy_name, &name, 0);
			return loaded;
		}
	};

	std::optional<texture_loader> discover_texture_loader()
	{
		const auto host = memory::find_module("libhost.so");
		const auto resources = memory::find_module("libresourcesystem.so");
		if ( !host || !resources ) return {};
		const auto system = memory::get_module_interface("libresourcesystem.so:ResourceSystem013");
		const auto table = memory::find_vtable_by_rtti(resources->base,"CResourceSystem");
		if ( !system || !table || memory::safe_read<std::uintptr_t>(system) != table ) return {};
		const auto precache = memory::resolve_in_module(*resources,
			"55 48 89 e5 41 56 41 55 49 89 d5 41 54 49 89 f4 53 48 89 fb 48 83 c4 80 48 8b 07 ff 90 ? ? ? ? 83 f8 03");
		const auto model_lookup = memory::resolve_in_module(*host,
			"48 85 f6 74 ? 80 3e 00 75 ? 31 c0 c3 ? ? ? 55 66 0f ef c0 48 89 e5 41 54 53 4c 8d a5");
		if ( !precache || !model_lookup ) return {};
		const auto executable = []( const auto& module, std::uintptr_t address ) {
			return std::any_of(module.segments.begin(), module.segments.end(), [&](const auto& s) {
				return s.executable && address >= s.begin && address < s.end;
			});
		};
		unsigned matches{};
		for ( std::size_t i = 0; i < 128; ++i )
		{
			const auto method = memory::safe_read<std::uintptr_t>(table + i * sizeof(std::uintptr_t)).value_or(0);
			if ( !executable(*resources,method) ) break;
			matches += method == precache;
		}
		if ( matches != 1 ) return {};
		const auto status_slot = memory::safe_read<std::uint32_t>(precache+29).value_or(0);
		if ( !status_slot || status_slot % sizeof(std::uintptr_t) || status_slot >= 1024 ) return {};
		const auto status = memory::safe_read<std::uintptr_t>(table+status_slot).value_or(0);
		if ( !executable(*resources,status) ) return {};
		std::array<std::byte, 178> code{};
		if ( !memory::copy_read(model_lookup,code.data(),code.size()) ) return {};
		const auto init = memory::resolve_in_bytes(code,"e8 ? ? ? ? f7 85 ? ? ? ? ff ff ff 3f",model_lookup);
		const auto type = memory::resolve_in_bytes(code,"be 76 6d 64 6c 4c 89 e7 e8 ? ? ? ?",model_lookup);
		const auto destroy = memory::resolve_in_bytes(code,"4c 89 e7 31 f6 e8 ? ? ? ?",model_lookup);
		if ( !init || !type || !destroy ) return {};
		const auto target = [](std::uintptr_t call) {
			const auto rel = memory::safe_read<std::int32_t>(call+1);
			return rel ? call+5+*rel : 0;
		};
		const auto make = target(init), set = target(type+8), free = target(destroy+5);
		if ( !executable(*host,make) || !executable(*host,set) || !executable(*host,free) ) return {};
		return texture_loader{system,status,precache,make,set,free};
	}

	struct material_creator {
		using parser = bool ( * )( void*, void*, const char*, const void*, const char*, unsigned );
		using construct_fn = void ( * )( void*, unsigned, unsigned );
		using destroy_fn = void ( * )( void*, unsigned );
		using create_fn = std::uintptr_t ( * )( std::uintptr_t, const char*, void*, unsigned, bool );
		std::uintptr_t system{}, table{};
		parser parse{};
		construct_fn construct{};
		destroy_fn destroy{};
		create_fn create{};

		std::uintptr_t load( const char* source, const char* name ) const
		{
			struct kv3_id { const char* name; std::uint64_t low, high; };
			const kv3_id format{ "generic", 0x41b818518343427e, 0xb5f447c23c0cdf8c };
			std::array<std::uint64_t, 2> root{};
			construct( root.data(), 1, 6 );
			const bool parsed = parse( root.data(), nullptr, source, &format, nullptr, 0 );
			const auto binding = parsed ? create( system, name, root.data(), 0, true ) : 0;
			destroy( root.data(), 0 );
			const auto object = binding ? memory::safe_read<std::uintptr_t>( binding ).value_or( 0 ) : 0;
			if ( !object || memory::safe_read<std::uintptr_t>( object ) != table ) return 0;
			std::atomic_ref<int>( *reinterpret_cast<int*>( binding + 0x20 ) ).fetch_add( 1, std::memory_order_relaxed );
			return binding;
		}
	};
	std::optional<material_creator> discover_creator()
	{
		const auto material = memory::find_module( "libmaterialsystem2.so" );
		const auto tier = memory::find_module( "libtier0.so" );
		if ( !material || !tier ) return {};
		const auto material_table = memory::find_vtable_by_rtti(material->base,"CMaterialSystem2");
		const auto object_table = memory::find_vtable_by_rtti(material->base,"CMaterial2");
		const auto create_address = memory::resolve_in_module(*material,"55 bf e0 07 00 00 48 89 e5 41 57 41 89 cf 41 56 49 89 f6 41 55 49 89 d5 41 54 45 89 c4 53 48 81 ec ? ? ? ?");
		const auto construct_address = memory::resolve_in_module(*tier,"55 48 89 e5 53 48 89 fb 48 83 ec 08 48 c7 07 01 00 00 00 40 80 fe 06");
		const auto destroy_address = memory::resolve_in_module(*tier,"55 48 89 e5 41 56 41 55 41 54 41 89 f4 53 0f b7 07 48 89 fb 66 c1 e8 02");
		if (!material_table || !object_table || !create_address || !construct_address || !destroy_address ||
			memory::safe_read<std::uintptr_t>(material_table + 28*8) != create_address) return {};
		// Validate the native material binding reference-count operation as well as
		// the creator entry; both are part of the ownership contract below.
		const auto code_ok=std::any_of(material->segments.begin(),material->segments.end(),[&](const auto& seg){return seg.executable && create_address>=seg.begin && create_address<seg.end && seg.end-create_address>=0xd00;});
		if (!code_ok || !memory::resolve_in_bytes(std::span(reinterpret_cast<const std::byte*>(create_address),0xd00),"f0 41 83 44 24 20 01",create_address)) return {};
		std::uintptr_t system = 0;
		for ( const auto& result : velocity::game::inspect_native_interfaces( ) )
			if ( result.name == "VMaterialSystem2_001" && result.state == velocity::game::interface_state::available && result.vtable == material_table ) system = result.object;
		if (!system) return {};
		auto* tier_hold = dlopen( tier->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
		auto* material_hold = dlopen( material->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
		const auto load = tier_hold ? reinterpret_cast<bool ( * )( void*, void*, const char*, const void*, const char*, unsigned )>( dlsym( tier_hold, "_Z7LoadKV3P10KeyValues3P10CUtlStringPKcRK7KV3ID_tS4_j" ) ) : nullptr;
		if ( !tier_hold || !material_hold || !load )
		{
			if ( tier_hold ) dlclose( tier_hold );
			if ( material_hold ) dlclose( material_hold );
			return {};
		}
		return material_creator{system,object_table,load,
			reinterpret_cast<material_creator::construct_fn>(construct_address),
			reinterpret_cast<material_creator::destroy_fn>(destroy_address),
			reinterpret_cast<material_creator::create_fn>(create_address)};
	}

	std::optional<material_creator>& shared_creator( )
	{
		static std::optional<material_creator> instance;
		static auto retry = std::chrono::steady_clock::time_point{ };
		if ( !instance )
		{
			const auto now = std::chrono::steady_clock::now( );
			if ( now >= retry )
			{
				retry = now + std::chrono::seconds( 1 );
				instance = discover_creator( );
			}
		}
		return instance;
	}

	std::optional<texture_loader>& shared_texture_loader( )
	{
		static std::optional<texture_loader> instance;
		static auto retry = std::chrono::steady_clock::time_point{ };
		if ( !instance )
		{
			const auto now = std::chrono::steady_clock::now( );
			if ( now >= retry )
			{
				retry = now + std::chrono::seconds( 1 );
				instance = discover_texture_loader( );
			}
		}
		return instance;
	}
	}

	bool precache_texture( const char* path )
	{
		if ( !path || !*path ) return false;
		auto& loader = shared_texture_loader( );
		return loader && loader->load( path );
	}

	std::uintptr_t create_runtime_material( const char* name, const char* kv3_source )
	{
		if ( !name || !*name || !kv3_source || !*kv3_source ) return 0;
		auto& creator = shared_creator( );
		if ( !creator ) return 0;
		const auto binding = creator->load( kv3_source, name );
		return binding ? memory::safe_read<std::uintptr_t>( binding ).value_or( 0 ) : 0;
	}

	std::uintptr_t material_vtable( )
	{
		auto& creator = shared_creator( );
		return creator ? creator->table : 0;
	}

	void poll()
	{
		const auto sky = requested_sky.load( std::memory_order_acquire );
		static bool chams_attempted{};
		static std::chrono::steady_clock::time_point next_sky_attempt{};
		const bool chams = !chams_attempted && requested.load( std::memory_order_acquire );
		const bool pending_colored = color_mat_has_pending.load( std::memory_order_acquire );
		const bool pending_custom = custom_mat_has_pending.load( std::memory_order_acquire );
		const bool load_sky = sky > 0 && sky < int(sky_bindings.size()) && !sky_bindings[sky].load(std::memory_order_relaxed) &&
			std::chrono::steady_clock::now() >= next_sky_attempt;
		if ( !chams && !pending_colored && !pending_custom && !load_sky ) return;
		auto& creator = shared_creator( );
		if ( !creator ) return;
		if ( chams )
		{
			chams_attempted = true;
			for ( std::size_t i = 0; i < detail::k_base_count; ++i )
			{
				const auto vis_name = "materials/velocity/" + std::string( detail::names[ i ] ) + ".vmat";
				if ( const auto binding = creator->load( detail::sources[ i ], vis_name.c_str() ) )
				{
					bindings[ i ] = binding;
					loaded[ i ].store( memory::read<std::uintptr_t>( binding ), std::memory_order_release );
				}

				const auto iz_idx = i + detail::k_base_count;
				const auto iz_name = "materials/velocity/" + std::string( detail::names[ i ] ) + "_iz.vmat";
				const auto iz_src = make_ignorez_source( detail::sources[ i ] );
				if ( const auto binding = creator->load( iz_src.c_str(), iz_name.c_str() ) )
				{
					bindings[ iz_idx ] = binding;
					loaded[ iz_idx ].store( memory::read<std::uintptr_t>( binding ), std::memory_order_release );
				}
			}
		}
		if ( pending_colored )
		{
			std::vector<std::uint64_t> batch;
			{
				std::lock_guard lock( color_mat_mutex );
				batch.swap( color_mat_pending );
				color_mat_has_pending.store( false, std::memory_order_release );
			}
			for ( const auto key : batch )
			{
				const std::uint32_t col = std::uint32_t( key & 0xffffffffu );
				const int id = int( key >> 32 );
				if ( id < 0 || id >= int( detail::k_total_count ) ) continue;
				const bool iz = id >= int( detail::k_base_count );
				const int base = id % int( detail::k_base_count );

				const float r = float( col & 0xffu ) / 255.0f;
				const float g = float( ( col >> 8 ) & 0xffu ) / 255.0f;
				const float b = float( ( col >> 16 ) & 0xffu ) / 255.0f;
				const float a = std::max( 0.05f, float( ( col >> 24 ) & 0xffu ) / 255.0f );

				std::string src = iz ? make_ignorez_source( detail::sources[ base ] ) : std::string( detail::sources[ base ] );

				char tint_buf[ 128 ]{};
				if ( base == detail::k_wireframe_base )
				{
					std::snprintf( tint_buf, sizeof( tint_buf ), "g_vOverrideColor = [%.4f, %.4f, %.4f, %.4f]", r, g, b, a );
					if ( const auto pos = src.find( "g_vOverrideColor = " ); pos != std::string::npos )
					{
						if ( const auto end = src.find( ']', pos ); end != std::string::npos )
							src.replace( pos, end - pos + 1, tint_buf );
					}
				}
				else
				{
					// Scale boost for metallic (2.5x) and bloom (5.5x); 3-comp for solidcolor, 4-comp for others
					const float mul = ( base == 4 ) ? 5.5f : ( base == 1 ) ? 2.5f : 1.0f;
					const bool is_solid = ( base == 0 || base == 4 );
					if ( is_solid )
						std::snprintf( tint_buf, sizeof( tint_buf ), "g_vColorTint = [%.4f, %.4f, %.4f]", r * mul, g * mul, b * mul );
					else
						std::snprintf( tint_buf, sizeof( tint_buf ), "g_vColorTint = [%.4f, %.4f, %.4f, %.4f]", r * mul, g * mul, b * mul, a );

					if ( const auto pos = src.find( "g_vColorTint = " ); pos != std::string::npos )
					{
						if ( const auto end = src.find( ']', pos ); end != std::string::npos )
							src.replace( pos, end - pos + 1, tint_buf );
					}
				}

				char name_buf[ 96 ]{};
				std::snprintf( name_buf, sizeof( name_buf ), "materials/velocity/c%d_%08x.vmat", id, col );
				if ( const auto binding = creator->load( src.c_str(), name_buf ) )
				{
					const auto mat = memory::read<std::uintptr_t>( binding );
					std::lock_guard lock( color_mat_mutex );
					color_mat_cache.emplace( key, mat );
				}
			}
		}
		if ( pending_custom )
		{
			std::vector<std::pair<std::string, std::string>> batch;
			{
				std::lock_guard lock( custom_mat_mutex );
				batch.swap( custom_mat_pending );
				custom_mat_has_pending.store( false, std::memory_order_release );
			}
			for ( const auto& [ name, src ] : batch )
			{
				if ( const auto binding = creator->load( src.c_str( ), name.c_str( ) ) )
				{
					const auto mat = memory::read<std::uintptr_t>( binding );
					std::lock_guard lock( custom_mat_mutex );
					custom_mat_cache[ name ] = mat;
				}
			}
		}
		if ( load_sky )
		{
			next_sky_attempt = std::chrono::steady_clock::now() + std::chrono::seconds(2);
			static std::optional<texture_loader> loader;
			if ( !loader ) loader = discover_texture_loader();
			const auto& catalog = skyboxes();
			if ( sky >= int(catalog.names.size()) ) return;
			constexpr auto builtin_count = int(std::size(resources::skyboxes::textures));
			const auto* texture = sky < builtin_count ? resources::skyboxes::textures[sky] :
				catalog.custom_textures[sky - builtin_count].c_str();
			const std::string_view tex_sv{ texture };
			std::string source;
			if ( tex_sv == "@anim_topo" )
			{
				source = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_complex.vfx"
	F_SELF_ILLUM = 1
	F_RENDER_BACKFACES = 1
	g_vColorTint = [0.06, 0.04, 0.12]
	g_flModelTintAmount = 1.0
	g_flSelfIllumBrightness = 4.2
	g_flSelfIllumScale = 2.0
	g_vSelfIllumTint = [1.0, 1.0, 1.0]
	g_flSelfIllumAlbedoFactor = 0.2
	g_vSelfIllumScrollSpeed = [0.055, 0.035]
	g_vTexCoordScrollSpeed = [0.015, 0.01]
	g_vTexCoordScale = [3.5, 3.5]
	g_bFogEnabled = 0
	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tNormal = resource:"materials/default/default_normal_tga_7652cb.vtex"
	g_tSelfIllumMask = resource:"materials/dev/water_waves.vtex"
})#";
			}
			else if ( tex_sv == "@anim_electric" )
			{
				source = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"
	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_RENDER_BACKFACES = 1
	F_TRANSLUCENT = 1
	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.95
	g_flColorBoost = 4.5
	g_vTexCoordScrollSpeed = [0.04, 0.025]
	g_vTexCoordScale = [3.0, 3.0]
	g_bFogEnabled = 0
	g_tColor = resource:"materials/particle/electrical/electrical_cracks.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_344101f8.vtex"
})#";
			}
			else
			{
				if ( !loader || !loader->load(texture) ) return;
				source = std::string(
					"<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n"
					"{ Shader = \"sky.vfx\" g_flBrightnessExposureBias = 0.0 g_flRenderOnlyExposureBias = 0.0 SkyTexture = resource:\"") +
					texture + "\" g_tSkyTexture = resource:\"" + texture + "\" }";
			}
			const auto name = "materials/velocity/sky_" + std::to_string(sky) + ".vmat";
			sky_bindings[sky].store( creator->load(source.c_str(),name.c_str()), std::memory_order_release );
		}
	}
}
