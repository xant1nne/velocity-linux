#include <utilities/debug_log.hpp>
#include <core/features/world/scene.hpp>
#include <core/features/world/world_material.hpp>
#include <core/settings.hpp>
#include <core/systems/entities.hpp>
#include <core/features/esp/primitive_buffer.hpp>
#include <string_view>
#include <vector>
#include <core/systems/materials.hpp>
#include <cstring>
#include <utilities/hooking/relative_call.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <utilities/atomic_snapshot.hpp>
#include <algorithm>
#include <numbers>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
namespace features::world {
	namespace {
		// System V passes and returns this trivial vec4 in xmm0/xmm1.
		using set_vector_fn = std::uintptr_t ( * )( std::uintptr_t, std::uint32_t, math::vector4 );
		using get_vector_fn = math::vector4 ( * )( std::uintptr_t, std::uint32_t, math::vector4 );
		using set_resource_fn = std::uintptr_t ( * )( std::uintptr_t, std::uint32_t, std::uintptr_t );
		std::atomic<set_vector_fn> set_vector{ };
		std::atomic<get_vector_fn> get_vector{ };
		std::atomic<set_resource_fn> original_resource{ };
		std::atomic<unsigned> vector_to_resource_offset{ };
		std::atomic<float> pending_gamma{ };
		std::atomic<float> pending_bloom{ };
		std::atomic<bool> bloom_enabled{ };
		std::atomic<bool> world_wetness_enabled{ };
		std::atomic<float> world_wetness_density{ 3.2f };
		std::atomic<float> world_wetness_speed{ 1.5f };
		struct foliage_wind {
			bool active{};
			math::vector3 sway{}, direction{};
		};
		using query_wind = void ( * )( std::uintptr_t, std::uintptr_t, math::vector3*, math::vector3*, math::vector3* );
		atomic_snapshot<foliage_wind> wanted_wind;
		std::atomic<query_wind> native_wind{};

		void read_world_wind( std::uintptr_t renderer, std::uintptr_t world, math::vector3* sway,
							 math::vector3* offset, math::vector3* direction )
		{
			native_wind.load( std::memory_order_acquire )( renderer, world, sway, offset, direction );
			if ( const auto wind = wanted_wind.read(); wind && wind->active )
			{
				*sway = wind->sway;
				*direction = wind->direction;
			}
		}

		bool attach_world_wind()
		{
			const auto renderer = memory::find_module( "libworldrenderer.so" );
			if ( !renderer ) return false;
			const auto table = memory::find_vtable_by_rtti( renderer->base, "CWorldRendererMgr" );
			const auto target = memory::resolve_in_module( *renderer,
				"55 48 89 e5 41 54 49 89 d4 53 48 89 fb 48 83 ec ? 48 63 97 ? ? ? ? 85 d2 7e ?" );
			const auto outputs = memory::resolve_in_module( *renderer,
				"f3 41 0f 11 44 24 08 41 0f 13 0c 24 48 89 11 f3 0f 11 51 08 48 83 c4 ? 5b 41 5c 5d c3" );
			const auto fallback = memory::resolve_in_module( *renderer,
				"48 8b 50 58 49 89 10 8b 40 60 f3 41 0f 7e 28 f3 0f 16 dd 0f 28 d5 41 89 40 08" );
			if ( !table || !target || outputs <= target || fallback <= outputs || fallback - target > 0x180 )
				return false;

			std::uintptr_t slot{};
			unsigned i = 0;
			for ( ; i < 256; ++i )
			{
				const auto address = table + i * sizeof( std::uintptr_t );
				const auto method = memory::safe_read<std::uintptr_t>( address ).value_or( 0 );
				if ( !std::ranges::any_of( renderer->segments, [method]( const auto& segment ) {
					return segment.executable && method >= segment.begin && method < segment.end;
				} ) ) break;
				if ( method != target ) continue;
				if ( slot ) return false;
				slot = address;
			}
			if ( !slot || i == 256 ) return false;
			static auto* hook = new hooking::dispatch;
			native_wind.store( reinterpret_cast<query_wind>( target ), std::memory_order_release );
			return hook->install_readonly( *renderer, slot - renderer->base, target,
										  reinterpret_cast<std::uintptr_t>( &read_world_wind ) );
		}

		void update_world_wind()
		{
			const auto& cfg = settings::g_world.m_weather;
			foliage_wind options;
			if ( cfg.wind.value && std::isfinite( cfg.wind_strength.value ) &&
				 std::isfinite( cfg.wind_turbulence.value ) && std::isfinite( cfg.wind_direction.value ) )
			{
				const auto radians = std::remainder( cfg.wind_direction.value, 360.f ) *
					( std::numbers::pi_v<float> / 180.f );
				const auto strength = std::clamp( cfg.wind_strength.value, 0.f, 5.f );
				const auto frequency = std::clamp( cfg.wind_turbulence.value, 0.f, 5.f );
				options = { true, { strength, frequency, frequency }, { std::cos( radians ), std::sin( radians ), 0.f } };
			}
			wanted_wind.publish( options );
			static bool attached{};
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( options.active && !attached )
			{
				const auto now = std::chrono::steady_clock::now();
				if ( now < retry ) return;
				retry = now + std::chrono::seconds( 1 );
				attached = attach_world_wind();
			}
		}

		constexpr std::uint32_t dof_hash = 0x2acab07c;
		struct depth_of_field {
			bool active{};
			math::vector4 distances{};
		};
		atomic_snapshot<depth_of_field> wanted_dof;
		std::atomic<get_vector_fn> native_dof{};

		math::vector4 read_dof( std::uintptr_t parameters, std::uint32_t hash, math::vector4 fallback )
		{
			if ( const auto value = wanted_dof.read(); hash == dof_hash && value && value->active )
				return value->distances;
			return native_dof.load( std::memory_order_acquire )( parameters, hash, fallback );
		}

		void update_dof()
		{
			const auto& cfg = settings::g_world.m_scene;
			depth_of_field options;
			const auto near_blurry = cfg.dof_near_blurry.value, near_crisp = cfg.dof_near_crisp.value;
			const auto far_crisp = cfg.dof_far_crisp.value, far_blurry = cfg.dof_far_blurry.value;
			if ( cfg.dof.value && std::isfinite( near_blurry ) && std::isfinite( near_crisp ) &&
				 std::isfinite( far_crisp ) && std::isfinite( far_blurry ) )
			{
				const auto near = std::clamp( near_crisp, 0.f, 100.f );
				const auto far = std::clamp( far_crisp, 100.f, 2000.f );
				options = { true, { std::clamp( far_blurry, far, 5000.f ), far, near,
									 std::clamp( near_blurry, 0.f, std::min( near, 50.f ) ) } };
			}
			wanted_dof.publish( options );
			static auto* hook = new hooking::relative_call;
			static auto retry = std::chrono::steady_clock::time_point{};
			if ( !options.active || hook->enabled() ) return;
			const auto now = std::chrono::steady_clock::now();
			if ( now < retry ) return;
			retry = now + std::chrono::seconds( 1 );

			const auto client = memory::find_module( "libclient.so" );
			if ( !client ) return;
			const auto getter = memory::resolve_in_module( *client,
				"48 89 fa 66 0f 6e d6 66 48 0f 7e cf 66 49 0f 7e c0 66 0f 70 c2 00 66 0f 6f c8 66 0f 76 0a 0f 50 c1 85 c0" );
			const auto setup = memory::resolve_in_module( *client,
				"be 7c b0 ca 2a 48 8b bd ? ? ? ? 66 0f ef c0 66 0f ef c9 8b 58 ? e8 ? ? ? ? ba 00 00 00 00 66 0f 6f d8 66 48 0f 7e c9" );
			if ( !getter || !setup ) return;
			const auto call = setup + 23;
			const auto rel = memory::safe_read<std::int32_t>( call + 1 );
			if ( !rel || call + 5 + *rel != getter ) return;
			native_dof.store( reinterpret_cast<get_vector_fn>( getter ), std::memory_order_release );
			if ( hook->bound() || hook->bind( *client, call - client->base, getter, reinterpret_cast<std::uintptr_t>( &read_dof ) ) )
				(void)hook->set_enabled( true );
		}

		struct sky_options {
			int material{};
			bool tint{};
			math::vector3 color{};
		};
		struct sky_layout {
			unsigned stride{}, object{}, bytes{}, material{}, tint{};
			std::uintptr_t object_table{};
		};
		using draw_sky_fn = void ( * )( std::uintptr_t, std::uintptr_t, const void*, int,
									 std::uintptr_t, std::uintptr_t, std::uintptr_t );
		atomic_snapshot<sky_options> wanted_sky;
		std::atomic<draw_sky_fn> native_sky{};
		sky_layout sky_fields;

		void draw_sky( std::uintptr_t descriptor, std::uintptr_t context, const void* batch, int count,
					   std::uintptr_t pass, std::uintptr_t view, std::uintptr_t statistics )
		{
			const auto next = native_sky.load( std::memory_order_acquire );
			const auto options = wanted_sky.read();
			const auto material = options ? systems::materials::skybox_binding( options->material ) : 0;
			if ( options && ( material || options->tint ) && batch && count > 0 && count <= 64 )
			{
				const auto& fields = sky_fields;
				alignas(16) std::array<std::byte, 64 * 192> records;
				alignas(16) std::array<std::byte, 512> sky;
				const auto length = unsigned(count) * fields.stride;
				auto* last = records.data() + length - fields.stride + fields.object;
				if ( memory::copy_read( reinterpret_cast<std::uintptr_t>( batch ), records.data(), length ) )
				{
					std::uintptr_t original{};
					std::memcpy( &original, last, sizeof(original) );
					if ( original && memory::copy_read( original, sky.data(), fields.bytes ) )
					{
						std::uintptr_t table{};
						std::memcpy( &table, sky.data(), sizeof(table) );
						if ( table != fields.object_table )
						{
							next( descriptor, context, batch, count, pass, view, statistics );
							return;
						}
						// The draw consumes this descriptor synchronously. Leave the
						// original scene object and material binding untouched.
						if ( material ) std::memcpy( sky.data() + fields.material, &material, sizeof(material) );
						if ( options->tint ) std::memcpy( sky.data() + fields.tint, &options->color, sizeof(options->color) );
						const auto replacement = sky.data();
						std::memcpy( last, &replacement, sizeof(replacement) );
						next( descriptor, context, records.data(), count, pass, view, statistics );
						return;
					}
				}
			}
			next( descriptor, context, batch, count, pass, view, statistics );
		}

		bool attach_sky()
		{
			const auto scene = memory::find_module( "libscenesystem.so" );
			if ( !scene ) return false;
			const auto table = memory::find_vtable_by_rtti( scene->base, "CSkyBoxObjectDesc" );
			const auto target = memory::resolve_in_module( *scene,
				"85 c9 0f 8e ? ? ? ? 48 63 c9 55 48 6b c9 ? 48 89 e5 41 57 41 56 41 55 41 54 53 48 81 ec ? ? ? ? 4c 8b 7c 0a ? 4d 85 ff" );
			const auto material = memory::resolve_in_module( *scene,
				"4d 8b af ? ? ? ? 4d 85 ed 0f 84 ? ? ? ? 41 8b 45 20 85 c0" );
			const auto tint = memory::resolve_in_module( *scene,
				"b8 2a 00 e6 99 66 0f 6f d1 4d 8b 87 ? ? ? ? f3 41 0f 10 9f ? ? ? ? 66 0f 6e c0" );
			const auto object_table = memory::find_vtable_by_rtti( scene->base, "CSceneSkyBoxObject" );
			const auto constructors = memory::find_patterns( *scene,
				"55 bf ? ? ? ? 48 89 e5 41 55 41 54 53 48 83 ec 08 e8 ? ? ? ? 4c 8d 25 ? ? ? ? 48 89 c3 48 8d 05 ? ? ? ? 48 89 de 48 c7 43 50 ff ff ff ff" );
			std::uintptr_t allocation{};
			for ( const auto start : constructors )
			{
				if ( !target || start <= target || start-target > 0x2400 ) continue;
				if ( allocation ) return false;
				allocation = start;
			}
			const auto frame_stats = memory::resolve_in_module( *scene,
				"48 8b 45 10 48 89 de ba 01 00 00 00 48 8d 3d ? ? ? ? 83 40 1c 01 e8 ? ? ? ? 48 8b 03 31 d2" );
			if ( !table || !object_table || !target || !allocation || material <= target || tint <= material || frame_stats <= tint ||
				 frame_stats - target > 0x1000 ) return false;
			const auto stride = memory::safe_read<std::uint8_t>(target + 15).value_or(0);
			const auto last = memory::safe_read<std::int8_t>(target + 39).value_or(0);
			const auto bytes = memory::safe_read<std::uint32_t>(allocation + 2).value_or(0);
			const auto mat = memory::safe_read<std::uint32_t>(material + 3).value_or(0);
			const auto rgb = memory::safe_read<std::uint32_t>(tint + 12).value_or(0);
			if ( stride < 32 || stride > 192 || stride % 8 || last >= 0 || -last > stride ||
				 bytes < 64 || bytes > 512 || mat < 24 || mat + 8 > bytes ||
				 rgb <= mat || rgb + 12 > bytes || memory::safe_read<std::uint32_t>(tint+21) != rgb+8 )
				return false;
			std::uintptr_t slot{};
			for ( unsigned i = 0; i < 64; ++i )
			{
				const auto address = table + i * sizeof( std::uintptr_t );
				const auto entry = memory::safe_read<std::uintptr_t>(address).value_or(0);
				if ( !std::ranges::any_of(scene->segments, [entry](const auto& segment) {
					return segment.executable && entry >= segment.begin && entry < segment.end;
				}) ) break;
				if ( entry != target ) continue;
				if ( slot ) return false;
				slot = address;
			}
			if ( !slot ) return false;
			static auto* hook = new hooking::dispatch;
			sky_fields = { stride, unsigned(stride + last), bytes, mat, rgb, object_table };
			native_sky.store( reinterpret_cast<draw_sky_fn>(target), std::memory_order_release );
			return hook->install_readonly( *scene, slot - scene->base, target, reinterpret_cast<std::uintptr_t>(&draw_sky) );
		}

		void update_sky()
		{
			const auto& cfg = settings::g_world.m_scene.skybox;
			const auto& color = cfg.skybox_color.value;
			const auto id = cfg.custom_skybox.value ? cfg.selected_skybox.value : 0;
			systems::materials::request_skybox(id);
			wanted_sky.publish( {id, cfg.custom_color.value, {color.r / 255.f, color.g / 255.f, color.b / 255.f}} );
			static bool attached{};
			static auto retry = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now();
			if ( !attached && ( id > 0 || cfg.custom_color.value ) && now >= retry )
			{
				retry = now + std::chrono::seconds(1);
				attached = attach_sky();
			}
		}

		enum class scene_material { unknown, world, cloud, sun };

		struct scene_object_colors {
			bool sky_enabled{}, world_enabled{};
			std::uint32_t cloud{}, sun{}, world{};
		};
		atomic_snapshot<scene_object_colors> wanted_scene_objects;
		using draw_mesh_array_fn = void ( * )( std::uintptr_t, std::uintptr_t,
			const features::esp::detail::mesh_primitive*, int, std::uintptr_t, std::uintptr_t, std::uintptr_t );
		std::array<std::atomic<draw_mesh_array_fn>, 3> native_scene_objects{};
		std::atomic<std::uintptr_t> scene_material_table{};
		using material_name_fn = const char* ( * )( std::uintptr_t );
		std::atomic<material_name_fn> scene_material_name{};

		scene_material classify_scene_material( std::uintptr_t material )
		{
			constexpr std::string_view clouds[]{
				"materials/effects/clouds_001.vmat",
				"materials/de_vertigo/vertigo_clouds_001.vmat",
				"materials/models/props/de_nuke/hr_nuke/nuke_skydome_001/nuke_clouds_003.vmat",
				"materials/models/props/de_nuke/hr_nuke/nuke_skydome_001/nuke_clouds_002.vmat",
				"materials/models/props/de_nuke/hr_nuke/nuke_skydome_001/nuke_clouds_001.vmat",
			};
			constexpr std::string_view sun[]{
				"materials/sun/overlay.vmat",
				"materials/effects/glows/sun_glow_001.vmat",
				"materials/de_train/hr_train_s2/effects/sun_disc_glow_01_clouded.vmat",
			};
			if ( !material ) return scene_material::unknown;
			// The render batch retains its material throughout this call.
			if ( memory::read<std::uintptr_t>(material) != scene_material_table.load(std::memory_order_relaxed) )
				return scene_material::unknown;
			const auto* name = scene_material_name.load(std::memory_order_relaxed)(material);
			if ( !name || !*name ) return scene_material::unknown;
			const std::string_view path = name;
			if ( std::ranges::find(clouds,path) != std::end(clouds) ) return scene_material::cloud;
			if ( (path.starts_with("materials/effects/glows/sun_disc_glow_") && path.ends_with(".vmat")) ||
				 std::ranges::find(sun,path) != std::end(sun) ) return scene_material::sun;
			if ( path.starts_with("materials/velocity/") ||
				 path.find("characters/") != std::string_view::npos ||
				 path.find("weapons/") != std::string_view::npos ||
				 path.find("viewmodels/") != std::string_view::npos ||
				 path.find("player/") != std::string_view::npos ||
				 path.find("arms/") != std::string_view::npos ||
				 path.find("glove") != std::string_view::npos ||
				 path.find("sleeve") != std::string_view::npos ||
				 path.find("sticker") != std::string_view::npos ||
				 path.find("chicken") != std::string_view::npos ||
				 path.find("hostage") != std::string_view::npos )
			{
				return scene_material::unknown;
			}
			return scene_material::world;
		}

		template <std::size_t Index>
		void draw_scene_objects( std::uintptr_t descriptor, std::uintptr_t context,
			const features::esp::detail::mesh_primitive* primitives, int count,
			std::uintptr_t view, std::uintptr_t layer, std::uintptr_t statistics )
		{
			using features::esp::detail::mesh_primitive;
			const auto next = native_scene_objects[Index].load(std::memory_order_acquire);
			const auto colors = wanted_scene_objects.read();
			const bool remap_base = world_materials_active( );
			const bool tint_active = colors && ( colors->sky_enabled || colors->world_enabled );
			if ( ( !tint_active && !remap_base ) || !primitives || count <= 0 || count > ( 1 << 16 ) )
			{
				next(descriptor,context,primitives,count,view,layer,statistics);
				return;
			}
			std::vector<mesh_primitive> copy;
			if ( tint_active )
			{
				std::uintptr_t previous{};
				scene_material part{};
				for ( int i = 0; i < count; ++i )
				{
					const auto material = primitives[i].material;
					if ( material != previous )
					{
						previous = material;
						part = classify_scene_material(material);
					}
					if ( part == scene_material::unknown ) continue;
					const bool is_world = part == scene_material::world;
					if ( is_world ? !colors->world_enabled : !colors->sky_enabled ) continue;
					const auto color = is_world ? colors->world :
						(part == scene_material::cloud ? colors->cloud : colors->sun);
					if ( primitives[i].color == color ) continue;
					if ( copy.empty() ) copy.assign(primitives,primitives+count);
					copy[i].color = color;
				}
			}
			auto* target = copy.empty() ? const_cast<mesh_primitive*>(primitives) : copy.data();
			if ( remap_base )
			{
				world_material_swap_guard guard( target, count );
				next(descriptor,context,target,count,view,layer,statistics);
				return;
			}
			next(descriptor,context,target,count,view,layer,statistics);
		}

		bool attach_scene_objects()
		{
			const auto scene = memory::find_module("libscenesystem.so");
			const auto materials = memory::find_module("libmaterialsystem2.so");
			if ( !scene || !materials ) return false;
			const auto animated = memory::find_vtable_by_rtti(scene->base,"CAnimatableSceneObjectDesc");
			const auto basic = memory::find_vtable_by_rtti(scene->base,"CBaseSceneObjectDesc");
			const auto material = memory::find_vtable_by_rtti(materials->base,"CMaterial2");
			const auto name = memory::resolve_in_module(*materials,
				"48 8b 47 ? 48 8d 15 ? ? ? ? 48 85 c0 48 0f 44 c2 c3 cc cc cc cc cc cc cc cc cc cc cc cc cc 48 8b 47 ? 48 85 c0");
			const auto animated_entry = memory::resolve_in_module(*scene,
				"55 48 89 e5 41 57 41 56 41 55 41 54 53 48 63 d9 48 81 ec ? ? ? ? 48 89 bd ? ? ? ? 4c 8b 6d 10 48 89 95");
			const auto base_entry = memory::resolve_in_module(*scene,
				"85 c9 7e 14 f6 42 63 20 75 06 e9 ? ? ? ? 90 e9 ? ? ? ? 0f 1f 00 c3");
			const auto animated_size = memory::resolve_in_module(*scene,
				"48 6b db 70 83 e0 01 88 85 ? ? ? ? 31 c0 66 89 85");
			const auto animated_material = memory::resolve_in_module(*scene,
				"4d 8b 66 20 4d 89 f5 49 39 f4 0f 84 ? ? ? ? 4d 85 e4");
			const auto basic_color = memory::resolve_in_module(*scene,
				"41 8b 46 50 89 85 ? ? ? ? 41 0f b7 46 5c 66 89 85 ? ? ? ? 41 0f b7 46 64");
			const auto base_path = base_entry ? memory::safe_read<std::int32_t>(base_entry+11) : std::nullopt;
			if ( !animated || !basic || !material || !name || !animated_entry || !base_entry || !base_path ||
				 animated_size <= animated_entry || animated_material <= animated_size || animated_material-animated_entry > 0x1000 ||
				 basic_color <= base_entry+15+*base_path || basic_color-(base_entry+15+*base_path) > 0x300 ||
				 memory::safe_read<std::uintptr_t>(material) != name ) return false;
			const std::array slots{animated+sizeof(std::uintptr_t),basic+sizeof(std::uintptr_t)};
			const std::array addresses{animated_entry,base_entry};
			const std::array replacements{&draw_scene_objects<0>,&draw_scene_objects<1>};
			static auto* hooks = new std::array<hooking::dispatch,2>;
			for ( std::size_t i = 0; i < slots.size(); ++i )
				if ( !(*hooks)[i].active() && memory::safe_read<std::uintptr_t>(slots[i]) != addresses[i] ) return false;
			scene_material_table.store(material,std::memory_order_relaxed);
			scene_material_name.store(reinterpret_cast<material_name_fn>(name),std::memory_order_relaxed);
			for ( std::size_t i = 0; i < slots.size(); ++i )
			{
				auto& hook = (*hooks)[i];
				native_scene_objects[i].store(reinterpret_cast<draw_mesh_array_fn>(addresses[i]),std::memory_order_release);
				if ( hook.active() || hook.install_readonly(*scene,slots[i]-scene->base,addresses[i],
														   reinterpret_cast<std::uintptr_t>(replacements[i])) ) continue;
				for ( auto& installed : *hooks ) if ( installed.active() ) (void)installed.reset();
				return false;
			}
			// Optional 3rd hook: CInstancedMeshSceneObjectDesc::DrawArray (slot 1, stride 0x70: 4d 6b f6 70)
			// so instanced static props & 3D skybox meshes receive both world_color and world_material.
			static auto* inst_hook = new hooking::dispatch;
			if ( !inst_hook->active() )
			{
				if ( const auto inst_table = memory::find_vtable_by_rtti(scene->base,"CInstancedMeshSceneObjectDesc") )
				{
					const auto inst_slot = inst_table + sizeof(std::uintptr_t);
					const auto inst_target = memory::safe_read<std::uintptr_t>(inst_slot).value_or(0);
					std::array<std::byte, 0x220> inst_code{};
					if ( inst_target && memory::copy_read(inst_target,inst_code.data(),inst_code.size()) &&
						 memory::resolve_in_bytes(inst_code,"4d 6b f6 70",inst_target) )
					{
						native_scene_objects[2].store(reinterpret_cast<draw_mesh_array_fn>(inst_target),std::memory_order_release);
						if ( inst_hook->install_readonly(*scene,inst_slot-scene->base,inst_target,
								 reinterpret_cast<std::uintptr_t>(&draw_scene_objects<2>)) )
						{
							velocity::debug::log("[worldmat] attached CInstancedMeshSceneObjectDesc::DrawArray slot=1 target=%#zx",
								inst_target - scene->base);
						}
					}
				}
			}
			return true;
		}

		void update_scene_objects()
		{
			const auto& cfg = settings::g_world.m_scene;
			const auto& sky = cfg.skybox;
			wanted_scene_objects.publish( {sky.custom_color.value, cfg.world_setting.value,
				std::uint32_t(sky.cloud_color.value), std::uint32_t(sky.sun_color.value), std::uint32_t(cfg.world_color.value)} );
			static bool attached{};
			static auto retry = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now();
			if ( !attached && (sky.custom_color.value || cfg.world_setting.value || cfg.world_material_enabled.value) && now >= retry )
			{
				retry = now + std::chrono::seconds(1);
				attached = attach_scene_objects();
			}
		}

		using prepare_aggregate_fn = void ( * )( std::uintptr_t, std::uintptr_t, std::uintptr_t );
		using allocate_instances_fn = int ( * )( std::uintptr_t, int, std::byte** );
		std::atomic<prepare_aggregate_fn> native_world{};
		std::atomic<allocate_instances_fn> native_instance_allocation{};
		std::atomic<std::uint32_t> wanted_world{};

		struct world_instance_ranges {
			struct range { std::byte* data; int count; };
			std::array<range, 1024> entries;
			std::size_t size{};
		};
		thread_local world_instance_ranges* world_ranges{};

		int allocate_world_instances( std::uintptr_t buffer, int count, std::byte** output )
		{
			const auto result = native_instance_allocation.load(std::memory_order_acquire)(buffer,count,output);
			if ( world_ranges && result >= 0 && output && *output && count > 0 &&
				 count <= 1 << 20 && world_ranges->size < world_ranges->entries.size() )
				world_ranges->entries[world_ranges->size++] = {*output,count};
			return result;
		}

		void prepare_world( std::uintptr_t descriptor, std::uintptr_t view, std::uintptr_t model )
		{
			const auto next = native_world.load(std::memory_order_acquire);
			const auto options = wanted_world.load(std::memory_order_relaxed);
			if ( !options || world_ranges )
			{
				next(descriptor,view,model);
				return;
			}
			world_instance_ranges ranges;
			world_ranges = &ranges;
			next(descriptor,view,model);
			world_ranges = nullptr;
			// The aggregate pass allocates disjoint ranges from the frame's
			// instance buffer. The native producer fills the packed RGB before
			// returning and the scene renderer submits the buffer afterwards.
			for ( std::size_t i = 0; i < ranges.size; ++i )
			{
				const auto [data,count] = ranges.entries[i];
				for ( int n = 0; n < count; ++n )
				{
					auto* field = data + n * 32;
					std::uint32_t color{};
					std::memcpy(&color,field,sizeof(color));
					color = (color & 0xff000000u) | (options & 0x00ffffffu);
					std::memcpy(field,&color,sizeof(color));
				}
			}
		}

		bool attach_world_color()
		{
			const auto scene = memory::find_module("libscenesystem.so");
			if ( !scene ) return false;
			const auto table = memory::find_vtable_by_rtti(scene->base,"CAggregateSceneObjectDesc");
			const auto target = memory::resolve_in_module(*scene,
				"55 48 89 f1 48 89 e5 41 57 49 89 f7 41 56 41 55 41 54 53 48 81 ec ? ? ? ? 48 89 bd");
			const auto arguments = memory::resolve_in_module(*scene,
				"48 8b 02 48 8b 58 28 48 8b 42 08 48 89 85 ? ? ? ? 48 8b 01 48 8b 80");
			const auto caller = memory::resolve_in_module(*scene,
				"48 8b 02 48 8b 40 28 48 8b 78 10 48 8b 07 ff 50 38 ba 01 00 00 00 f0 0f c1");
			const auto alloc = memory::resolve_in_module(*scene,
				"55 48 63 c6 48 89 f9 48 89 e5 41 55 48 89 c7 41 54 53 48 89 d3 48 83 ec ? f0 48 0f c1 81");
			const auto range_store = memory::resolve_in_module(*scene,
				"49 63 d4 48 c1 e2 05 48 01 d0 48 89 03 48 83 c4 ? 44 89 e0");
			const auto call = memory::resolve_in_module(*scene,
				"8b 70 04 49 89 c6 48 8d 3d ? ? ? ? 48 8d 95 ? ? ? ? 48 89 8d ? ? ? ? e8 ? ? ? ? 48 8b 8d ? ? ? ? 41 89 46");
			const auto populate = memory::resolve_in_module(*scene,
				"48 c1 e2 05 48 03 95 ? ? ? ? 66 0f 3a 22 c0 01 89 f0 c1 e0 14 66 0f d6 02 c7 42 08 ff ff ff ff");
			const auto normal = memory::resolve_in_module(*scene,
				"48 c1 e2 05 48 03 95 ? ? ? ? 66 0f 3a 22 c0 01 c7 42 08 ff ff ff ff 66 0f d6 02");
			if ( !table || !target || !alloc || !caller || arguments <= target || arguments-target > 0x180 || range_store <= alloc || range_store-alloc > 0x100 ||
				 call <= target || populate <= call || normal <= populate || normal-target > 0x1800 ) return false;
			const auto slot = table + 7 * sizeof(std::uintptr_t);
			const auto endpoint = call + 27;
			const auto rel = memory::safe_read<std::int32_t>(endpoint+1);
			if ( !rel || memory::safe_read<std::uint8_t>(endpoint) != 0xe8 || endpoint+5+*rel != alloc ||
				 memory::safe_read<std::uintptr_t>(slot) != target ) return false;
			static auto* allocation_hook = new hooking::relative_call;
			static auto* prepare_hook = new hooking::dispatch;
			native_instance_allocation.store(reinterpret_cast<allocate_instances_fn>(alloc),std::memory_order_release);
			native_world.store(reinterpret_cast<prepare_aggregate_fn>(target),std::memory_order_release);
			if ( (!allocation_hook->bound() && !allocation_hook->bind(*scene,endpoint-scene->base,alloc,
							reinterpret_cast<std::uintptr_t>(&allocate_world_instances))) || !allocation_hook->set_enabled(true) )
				return false;
			if ( prepare_hook->install_readonly(*scene,slot-scene->base,target,reinterpret_cast<std::uintptr_t>(&prepare_world)) )
				return true;
			(void)allocation_hook->restore();
			return false;
		}

		void update_world_color()
		{
			const auto& cfg = settings::g_world.m_scene;
			const auto& color = cfg.world_color.value;
			wanted_world.store(cfg.world_setting.value ?
				(0x01000000u | std::uint32_t(color.r) | (std::uint32_t(color.g) << 8) | (std::uint32_t(color.b) << 16)) : 0,
				std::memory_order_relaxed);
			static bool attached{};
			static auto retry = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now();
			if ( !attached && cfg.world_setting.value && now >= retry )
			{
				retry = now + std::chrono::seconds(1);
				attached = attach_world_color();
			}
		}

		using upload_lighting_fn = void ( * )( std::uintptr_t, std::uintptr_t, unsigned, unsigned,
											  std::byte* const*, unsigned );
		struct lighting_options {
			bool enabled{};
			math::vector3 tint{};
		};
		struct lighting_layout {
			std::uintptr_t return_address{};
			unsigned buffer_bytes{}, rgb_offset{};
		};
		atomic_snapshot<lighting_options> wanted_lighting;
		atomic_snapshot<lighting_layout> native_lighting_layout;
		std::atomic<upload_lighting_fn> native_lighting{};

		void upload_lighting( std::uintptr_t context, std::uintptr_t buffer, unsigned first, unsigned count,
							  std::byte* const* data, unsigned bytes )
		{
			const auto next = native_lighting.load( std::memory_order_acquire );
			if ( first == 0 && (count == 2 || count == 3) )
			{
				const auto layout = native_lighting_layout.read();
				const auto caller = reinterpret_cast<std::uintptr_t>( __builtin_extract_return_addr( __builtin_return_address(0) ) );
				if ( layout && caller == layout->return_address && bytes == layout->buffer_bytes )
				{
					const auto options = wanted_lighting.read();
					// The scene owns these separate stack buffers. The Vulkan
					// context copies their contents before returning.
					for ( unsigned i = 0; options && options->enabled && i < count; ++i )
					{
						auto* rgb = data[i] + layout->rgb_offset;
						math::vector3 original;
						std::memcpy( &original, rgb, sizeof(original) );
						const auto peak = std::max( {original.x, original.y, original.z} );
						if ( peak > 0.f && std::isfinite( peak ) )
						{
							const auto tint = options->tint * peak;
							std::memcpy( rgb, &tint, sizeof(tint) );
						}
					}
				}
			}
			next( context, buffer, first, count, data, bytes );
		}

		bool attach_lighting()
		{
			const auto scene = memory::find_module( "libscenesystem.so" );
			const auto renderer = memory::find_module( "librendersystemvulkan.so" );
			if ( !scene || !renderer ) return false;
			const auto buffer = memory::resolve_in_module( *scene,
				"48 8d 85 ? ? ? ? ba ? ? ? ? 31 f6 48 89 c7 48 89 85 ? ? ? ? e8 ? ? ? ? 41 8b 87" );
			const auto red = memory::resolve_in_module( *scene,
				"f3 0f 10 8a ? ? ? ? 48 8d 0d ? ? ? ? f3 0f 10 82 ? ? ? ? f3 0f 11 8d ? ? ? ? f3 0f 10 8a ? ? ? ?" );
			const auto green = memory::resolve_in_module( *scene,
				"f3 0f 11 8d ? ? ? ? f3 0f 10 8a ? ? ? ? f3 0f 11 85 ? ? ? ? f3 0f 11 8d ? ? ? ? f3 0f 10 82" );
			const auto copy = memory::resolve_in_module( *scene,
				"48 8b b5 ? ? ? ? 4c 8d a5 ? ? ? ? ba ? ? ? ? 4c 89 e7 89 85 ? ? ? ? e8 ? ? ? ? 4c 8b 03 be 0b 00 00 00" );
			const auto copy_extra = memory::resolve_in_module( *scene,
				"4c 8d b5 ? ? ? ? ba ? ? ? ? 4c 89 e6 4c 89 f7 e8 ? ? ? ? 4c 8b 03 be 0b 00 00 00" );
			const auto ordinary = memory::resolve_in_module( *scene,
				"48 8b 85 ? ? ? ? 4c 89 a5 ? ? ? ? b9 02 00 00 00 c7 85 ? ? ? ? 02 00 00 00 48 89 85 ? ? ? ?" );
			const auto upload = memory::resolve_in_module( *scene,
				"48 8b bd ? ? ? ? 4c 8d 85 ? ? ? ? 41 b9 ? ? ? ? 31 d2 49 8b b7 ? ? ? ? 48 8b 07 ff 90 ? ? ? ?" );
			const auto extra = memory::resolve_in_module( *scene,
				"b9 03 00 00 00 c7 85 ? ? ? ? 03 00 00 00 4c 89 b5 ? ? ? ? 48 89 85 ? ? ? ? e9 ? ? ? ?" );
			if ( !buffer || red <= buffer || green != red + 39 || copy <= green || ordinary <= copy ||
				 upload != ordinary + 36 || upload - buffer > 0x1800 || copy_extra <= upload ||
				 extra <= copy_extra || extra - upload > 0x600 )
				return false;

			const auto start = memory::safe_read<std::int32_t>( buffer + 3 ).value_or(0);
			const auto size = memory::safe_read<std::uint32_t>( buffer + 8 ).value_or(0);
			const auto red_store = memory::safe_read<std::int32_t>( red + 27 ).value_or(0);
			const auto offset = std::int64_t(red_store) - start;
			const auto red_load = memory::safe_read<std::uint32_t>( red + 4 ).value_or(0);
			const auto list = memory::safe_read<std::int32_t>( upload + 10 ).value_or(0);
			const auto slot_offset = memory::safe_read<std::uint32_t>( upload + 34 ).value_or(0);
			const auto source_slot = memory::safe_read<std::int32_t>( buffer + 20 );
			const auto extra_jump = memory::safe_read<std::int32_t>( extra + 30 );
			const auto first_copy = memory::safe_read<std::int32_t>( copy + 29 );
			const auto second_copy = memory::safe_read<std::int32_t>( copy_extra + 19 );
			// Both branches submit the original buffer and consecutive, full
			// stack copies. Require the same RGB layout in all submitted views.
			if ( start >= 0 || red_store >= 0 || offset < 0 || offset % 16 ||
				 size > 0x10000 || offset + 16 > size || !red_load || red_load > 0x10000 ||
				 memory::safe_read<std::int32_t>( green + 4 ) != std::int64_t(red_store) + 4 ||
				 memory::safe_read<std::int32_t>( green + 28 ) != std::int64_t(red_store) + 8 ||
				 memory::safe_read<std::uint32_t>( red + 35 ) != red_load + 4 ||
				 memory::safe_read<std::uint32_t>( green + 12 ) != red_load + 8 ||
				 !source_slot || *source_slot >= 0 ||
				 memory::safe_read<std::int32_t>( ordinary + 3 ) != source_slot ||
				 memory::safe_read<std::int32_t>( copy + 3 ) != source_slot ||
				 memory::safe_read<std::int32_t>( copy + 10 ) != std::int64_t(start) + size ||
				 memory::safe_read<std::int32_t>( copy_extra + 3 ) != std::int64_t(start) + 2 * size ||
				 memory::safe_read<std::uint32_t>( copy + 15 ) != size ||
				 memory::safe_read<std::uint32_t>( copy_extra + 8 ) != size ||
				 !first_copy || !second_copy || copy + 33 + *first_copy != copy_extra + 23 + *second_copy ||
				 memory::safe_read<std::uint32_t>( upload + 16 ) != size || list >= 0 ||
				 memory::safe_read<std::int32_t>( ordinary + 32 ) != list ||
				 memory::safe_read<std::int32_t>( ordinary + 10 ) != std::int64_t(list) + 8 ||
				 memory::safe_read<std::int32_t>( extra + 25 ) != list ||
				 memory::safe_read<std::int32_t>( extra + 18 ) != std::int64_t(list) + 16 ||
				 !extra_jump || extra + 34 + *extra_jump != upload ||
				 !slot_offset || slot_offset % sizeof(std::uintptr_t) || slot_offset >= 256 * sizeof(std::uintptr_t) )
				return false;

			const auto target = memory::resolve_in_module( *renderer,
				"48 89 f0 89 d6 44 89 ca 83 78 ? 01 44 8b 48 ? 74 ? 44 39 ca 74 ? c3" );
			const std::array tables{
				memory::find_vtable_by_rtti( renderer->base, "CRenderContextVulkan" ),
				memory::find_vtable_by_rtti( renderer->base, "CRenderContextVulkan_SoftwareCommandLists" ),
			};
			if ( !target || !tables[0] || !tables[1] || tables[0] == tables[1] ) return false;

			static auto* hooks = new std::array<hooking::dispatch, tables.size()>;
			for ( std::size_t i = 0; i < tables.size(); ++i )
				if ( !(*hooks)[i].active() && memory::safe_read<std::uintptr_t>( tables[i] + slot_offset ) != target )
					return false;

			native_lighting_layout.publish( {upload + 38, size, unsigned(offset)} );
			native_lighting.store( reinterpret_cast<upload_lighting_fn>(target), std::memory_order_release );
			for ( std::size_t i = 0; i < tables.size(); ++i )
			{
				auto& hook = (*hooks)[i];
				if ( !hook.active() && !hook.install_readonly( *renderer, tables[i] + slot_offset - renderer->base,
					 target, reinterpret_cast<std::uintptr_t>(&upload_lighting) ) )
					return false;
			}
			return true;
		}

		void update_lighting()
		{
			const auto& cfg = settings::g_world.m_scene;
			const auto& color = cfg.lighting_color.value;
			const bool enabled = cfg.lighting.value && std::isfinite( cfg.lighting_intensity.value );
			static bool attached{};
			if ( enabled && !attached )
			{
				static auto retry = std::chrono::steady_clock::time_point{};
				const auto now = std::chrono::steady_clock::now();
				if ( now >= retry )
				{
					retry = now + std::chrono::seconds(1);
					attached = attach_lighting();
				}
			}
			const auto scale = enabled ? std::clamp( cfg.lighting_intensity.value, 0.f, 2.f ) / 255.f : 0.f;
			wanted_lighting.publish( {enabled && attached, {color.r * scale, color.g * scale, color.b * scale}} );
		}

		std::uintptr_t set_bloom_vector( std::uintptr_t vectors, std::uint32_t hash, math::vector4 value )
		{
			if ( bloom_enabled.load( std::memory_order_relaxed ) ) {
				const auto t=pending_bloom.load( std::memory_order_relaxed );
				float v{}; bool matched=true;
				switch ( hash ) {
				case 0x565eaf76: v=.3f+t*1.2f; break;
				case 0xba98a9b0: v=1.5f-t*1.2f; break;
				case 0x2ae72b37: v=.5f+t*1.5f; break;
				case 0xb692902e: v=.2f+t*.6f; break;
				case 0x1313a424: v=.1f+t*.4f; break;
				default: matched=false; break;
				}
				if ( matched ) value={v,v,v,v};
			}
			return set_vector.load( std::memory_order_acquire )( vectors, hash, value );
		}
		void poll_bloom( )
		{
			static bool ready{};
			if ( ready || !bloom_enabled.load( std::memory_order_relaxed ) ) return;
			static auto retry=std::chrono::steady_clock::time_point{};
			const auto now=std::chrono::steady_clock::now(); if (now<retry) return; retry=now+std::chrono::seconds(1);
			const auto module=memory::find_module("libclient.so");
			const auto setter=reinterpret_cast<std::uintptr_t>(set_vector.load(std::memory_order_acquire));
			if (!module || !setter) return;
			const auto gamma=memory::resolve_in_module(*module,"be 87 0a 47 24 4c 89 f7 f3 0f 10 58 58 0f c6 db 00 0f 29 9d e0 fb ff ff f3 0f 7e 85 e0 fb ff ff f3 0f 7e 8d e8 fb ff ff e8 ? ? ? ?");
			if (!gamma || gamma<0x400) return;
			auto region=*module;
			for (auto& s:region.segments) { s.begin=std::max(s.begin,gamma-0x400); s.end=std::min(s.end,gamma); }
			constexpr const char* patterns[]{
				"be b0 a9 98 ba 4c 89 f7 f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",
				"be 37 2b e7 2a 4c 89 f7 0f c6 e4 00 0f 29 a5 ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",
				"be 24 a4 13 13 4c 89 f7 f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",
				"be 2e 90 92 b6 4c 89 f7 f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",
				"be 76 af 5e 56 4c 89 f7 f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?" };
			constexpr unsigned call_offsets[]{24,35,24,24,24};
			std::vector<std::uintptr_t> calls;
			for (unsigned i=0;i<std::size(patterns);++i) {
				const auto matches=memory::find_patterns(region,patterns[i]);
				if (matches.size()!=1) return;
				calls.push_back(matches.front()+call_offsets[i]);
			}
			// The bloom threshold and composite passes build their own parameter
			// blocks; changing the final postprocess block alone misses them.
			struct site_pattern { const char* bytes; unsigned call; unsigned count; };
			constexpr site_pattern other[]{
				{"be 76 af 5e 56 48 8b bd ? ? ? ? f3 0f 10 40 04 f3 0f 5f 40 08 f3 0f 10 50 0c 0f 28 c8 f3 0f 5f ca 0f 28 f9 0f c6 ff 00 0f 29 bd ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",64,1},
				{"be b0 a9 98 ba 48 8b bd ? ? ? ? f3 0f 10 78 10 0f c6 ff 00 0f 29 bd ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",44,1},
				{"be 37 2b e7 2a 48 8b bd ? ? ? ? f3 0f 10 40 14 f3 0f 5f 05 ? ? ? ? 0f 28 f8 0f c6 ff 00 0f 29 bd ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",55,1},
				{"be 24 a4 13 13 48 8b bd ? ? ? ? f3 0f 10 78 18 0f c6 ff 00 0f 29 bd ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",44,1},
				{"be b0 a9 98 ba 49 81 4f 40 ? ? ? ? 48 89 c7 f3 41 0f 10 65 10 0f c6 e4 00 0f 29 65 80 f3 0f 7e 45 80 f3 0f 7e 4d 88 48 89 45 80 e8 ? ? ? ?",44,1},
				{"be 37 2b e7 2a f3 0f 5f 05 ? ? ? ? 48 8b 7d 80 0f 28 e8 0f c6 ed 00 0f 29 ad ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",47,1},
				{"be 24 a4 13 13 f3 41 0f 10 75 18 0f c6 f6 00 0f 29 b5 ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",38,1},
				{"be 2e 90 92 b6 f3 41 0f 10 7d 04 0f c6 ff 00 0f 29 bd ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",38,1},
				{"be 76 af 5e 56 f3 41 0f 5f 45 08 f3 41 0f 10 55 0c 48 8b 7d 80 f3 0f 5f c2 0f 28 d8 0f c6 db 00 0f 29 9d ? ? ? ? f3 0f 7e 8d ? ? ? ? f3 0f 7e 85 ? ? ? ? e8 ? ? ? ?",55,1},
				{"49 8d bc 24 d0 00 00 00 be 2e 90 92 b6 f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ?",29,2},
			};
			for (const auto& site:other) {
				const auto matches=memory::find_patterns(*module,site.bytes);
				if (matches.size()!=site.count) return;
				for (const auto address:matches) calls.push_back(address+site.call);
			}
			if (calls.size()!=16) return;
			for (const auto call:calls) {
				const auto op=memory::safe_read<std::uint8_t>(call); const auto rel=memory::safe_read<std::int32_t>(call+1);
				if (op!=0xe8 || !rel || std::uintptr_t(std::intptr_t(call+5)+*rel)!=setter) return;
			}
			static auto* hooks=new std::array<hooking::relative_call,16>;
			for (unsigned i=0;i<calls.size();++i) {
				auto& hook=(*hooks)[i];
				if ((!hook.bound() && !hook.bind(*module,calls[i]-module->base,setter,reinterpret_cast<std::uintptr_t>(&set_bloom_vector))) || !hook.set_enabled(true)) {
					for (auto& installed:*hooks) (void)installed.restore(); return;
				}
			}
			ready=true;
			velocity::debug::log("bloom_runtime_ready");
		}
		std::uintptr_t set_resource( std::uintptr_t resources, std::uint32_t hash, std::uintptr_t value )
		{
			const auto next = original_resource.load( std::memory_order_acquire );
			const auto vectors = resources - vector_to_resource_offset.load( std::memory_order_relaxed );
			const auto gamma = pending_gamma.load( std::memory_order_acquire );
			const bool active = valid_gamma( gamma );
			if ( bloom_enabled.load( std::memory_order_relaxed ) )
			{
				const auto t = pending_bloom.load( std::memory_order_relaxed );
				for ( const auto& [hash, v] : std::array<std::pair<std::uint32_t, float>, 5>{{
					{0x565eaf76, .3f+t*1.2f}, {0xba98a9b0, 1.5f-t*1.2f},
					{0x2ae72b37, .5f+t*1.5f}, {0xb692902e, .2f+t*.6f}, {0x1313a424, .1f+t*.4f} }} )
					( void )set_vector.load( std::memory_order_acquire )( vectors, hash, {v,v,v,v} );
			}
			if ( world_wetness_enabled.load( std::memory_order_relaxed ) )
			{
				static const auto wet_start = std::chrono::steady_clock::now( );
				const float elapsed = std::chrono::duration<float>( std::chrono::steady_clock::now( ) - wet_start ).count( );
				const float d = world_wetness_density.load( std::memory_order_relaxed );
				const float t_rain = elapsed * world_wetness_speed.load( std::memory_order_relaxed );
				auto setter = set_vector.load( std::memory_order_acquire );
				( void )setter( vectors, 0x374C1B3Cu, { 1.0f, 1.0f, 1.0f, 1.0f } );
				( void )setter( vectors, 0x0F592812u, { d, d, d, d } );
				( void )setter( vectors, 0x2DBEE393u, { t_rain, t_rain, t_rain, t_rain } );
			}
			if ( active )
			{
				// Gamma's own call straddles a cache line; both branches finalize it here before drawing.
				const auto before = get_vector.load( std::memory_order_acquire )( vectors, 0x24470a87, { } );
				const auto wanted = active ? math::vector4{ gamma, gamma, gamma, gamma } : before;
				( void )set_vector.load( std::memory_order_acquire )( vectors, 0x24470a87, wanted );
			}
			return next( resources, hash, value );
		}
	} // namespace
	void update_scene( )
	{
		update_world_wind();
		update_dof();
		update_sky();
		update_scene_objects();
		update_world_color();
		update_lighting();
		const auto& cfg = settings::g_world.m_scene;
		float gamma = cfg.gamma.value ? cfg.gamma_value.value : 0.f;
		float bloom=std::isfinite(cfg.bloom_value.value) ? std::clamp(cfg.bloom_value.value,0.f,2.f) : 0.f;
		bool use_bloom=cfg.bloom.value && std::isfinite(cfg.bloom_value.value);
		pending_bloom.store(bloom,std::memory_order_relaxed);
		bloom_enabled.store(use_bloom,std::memory_order_relaxed);
		pending_gamma.store( gamma, std::memory_order_release );
		const auto& wcfg = settings::g_world.m_weather;
		const bool use_wetness = ( wcfg.surface_effects.value && wcfg.surface_mode.value == decltype( wcfg.surface_mode.value )::wetness ) ||
								 ( wcfg.enabled.value && static_cast<int>( wcfg.type.value ) == 1 );
		const float wet_d = std::isfinite( wcfg.wetness_density.value ) ? std::clamp( wcfg.wetness_density.value, 0.f, 5.f ) : 3.2f;
		const float wet_s = std::isfinite( wcfg.wetness_speed.value ) ? std::clamp( wcfg.wetness_speed.value, 0.f, 3.f ) : 1.5f;
		world_wetness_enabled.store( use_wetness, std::memory_order_relaxed );
		world_wetness_density.store( use_wetness && !wcfg.surface_effects.value ? std::max( wet_d, 3.2f ) : wet_d, std::memory_order_relaxed );
		world_wetness_speed.store( use_wetness && !wcfg.surface_effects.value ? std::max( wet_s, 1.5f ) : wet_s, std::memory_order_relaxed );
		static bool ready = false;
		if ( ready ) { poll_bloom(); return; }
		if ( !valid_gamma( gamma ) && !bloom_enabled.load(std::memory_order_relaxed) && !use_wetness ) return;
		static auto retry = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry ) return;
		retry = now + std::chrono::seconds( 1 );
		const auto client = memory::find_module( "libclient.so" );
		if ( !client ) return;
		const auto setter = memory::resolve_in_module( *client, "55 66 0f 6e d6 48 89 e5 53 48 89 fb 48 83 ec 28 0f 29 65 e0 48 8b 55 e8 66 0f 6f e0 66 0f 70 c2 00 66 0f 6f d8 66 48 0f 3a 22 e2 01 66 0f 6c e1" );
		const auto getter = memory::resolve_in_module( *client, "48 89 fa 66 0f 6e d6 66 48 0f 7e cf 66 49 0f 7e c0 66 0f 70 c2 00 66 0f 6f c8 66 0f 76 0a 0f 50 c1 85 c0 75 7b 66 0f 6f c8 b9 04 00 00 00 66 0f 76 4a 10 0f 50 c1 85 c0 75 68 48 8b 82 a8 00 00 00 48 85 c0 74 42 66 0f 6f c8 66 0f 76 48 10 0f 50 c9 85 c9 74 2a 48 8d 35 ? ? ? ? 48 63 0c 8e 48 83 f9 03 77 19 48 83 c1 01 48 c1 e1 04 48 01 c8 f3 0f 7e 48 18 f3 0f 7e 40 10 c3 0f 1f 00 48 8b 00 48 85 c0 75 be 48 8b 92 a0 00 00 00 48 85 d2 75 82 66 48 0f 6e cf 66 49 0f 6e c0 c3 90 31 c9 48 8d 35 ? ? ? ? 03 0c 86 48 63 c1 48" );
		const auto target = memory::resolve_in_module( *client, "55 66 0f 6e c6 48 89 e5 41 54 66 0f 70 d0 00 66 0f 6f da 53 49 89 d4 48 89 fb 48 83 ec 10 66 0f 6f 0f 66 0f 76 d9 0f 50 c3 85 c0 74 3b 48 8d 15 ? ? ? ? 48 63 04 82 48 83 f8 03 77 2a 48 83 c0 01 48 c1 e0 04 48 01 f8 49 8b 14 24 48 89 10 41 8b 54 24 08 89 50 08 48 83 c4 10 5b 41 5c 5d c3" );
		const auto vectors = memory::resolve_in_module( *client,
			"be f0 fb aa 2e 0f c6 ff 00 4d 8d b4 24 ? ? ? ? 0f 29 bd ? ? ? ? 0f c6 f6 00" );
		const auto gamma_site = memory::resolve_in_module( *client,
			"be 87 0a 47 24 4c 89 f7 f3 0f 10 58 ? 0f c6 db 00 0f 29 9d ? ? ? ? f3 0f 7e 85 ? ? ? ? f3 0f 7e 8d ? ? ? ? e8 ? ? ? ? 45 84 ff 0f 84 ? ? ? ?" );
		const auto block_a = memory::resolve_in_module( *client, "4d 8d bc 24 ? ? ? ? 4c 89 ff 48 89 c2 48 c1 ea 1f 48 31 d0 48 8b 95 ? ? ? ? 49 31 84 24 ? ? ? ? 49 8b 45 10 c7 85 ? ? ? ? 00 00 00 00 48 89 85 ? ? ? ? e8 ? ? ? ? 49 8b 45 18 4c 89 ff be 76 ff 8d cd 48 8b 95 ? ? ? ? c7 85 ? ? ? ? 00 00 00 00 48 89 85 ? ? ? ? e8 ? ? ? ?" );
		const auto block_b = memory::resolve_in_module( *client, "48 8b 85 ? ? ? ? 49 8d bc 24 ? ? ? ? be 79 eb d4 a2 48 8b 95 ? ? ? ? c7 85 ? ? ? ? 00 00 00 00 48 89 85 ? ? ? ? e8 ? ? ? ? 49 8b 04 24 4c 89 e7 f3 0f 10 05 ? ? ? ? ff 50 50 e9 ? ? ? ?" );
		if ( !setter || !getter || !target || !vectors || gamma_site <= vectors || gamma_site - vectors > 0x600 ||
			 block_a <= gamma_site || block_b <= block_a || block_b - gamma_site > 0x1000 ) return;
		const auto vector_offset = memory::safe_read<std::uint32_t>( vectors + 13 ).value_or( 0 );
		const auto resource_offset = memory::safe_read<std::uint32_t>( block_a + 4 ).value_or( 0 );
		const auto gamma_call = memory::safe_read<std::int32_t>( gamma_site + 41 );
		const auto second_branch = memory::safe_read<std::int32_t>( gamma_site + 50 );
		if ( !vector_offset || vector_offset % 16 || resource_offset <= vector_offset ||
			 resource_offset > 0x1000 || resource_offset % 16 ||
			 memory::safe_read<std::uint32_t>( block_b + 11 ) != resource_offset ||
			 !gamma_call || gamma_site + 45 + *gamma_call != setter || !second_branch ) return;
		const auto alternate = gamma_site + 54 + *second_branch;
		if ( alternate <= block_a || alternate >= block_b || block_b - alternate > 0x400 ) return;
		const std::array calls{ block_a + 0x39, block_b + 0x2c };
		for ( const auto site : calls ) {
			const auto op = memory::safe_read<std::uint8_t>( site );
			const auto rel = memory::safe_read<std::int32_t>( site + 1 );
			if ( op != 0xe8 || !rel || site + 5 + *rel != target ) return;
		}
		set_vector.store( reinterpret_cast<set_vector_fn>( setter ), std::memory_order_release );
		get_vector.store( reinterpret_cast<get_vector_fn>( getter ), std::memory_order_release );
		vector_to_resource_offset.store( resource_offset - vector_offset, std::memory_order_relaxed );
		original_resource.store( reinterpret_cast<set_resource_fn>( target ), std::memory_order_release );
		static auto* hooks = new std::array<hooking::relative_call, calls.size()>;
		for ( unsigned i = 0; i < hooks->size( ); ++i )
		{
			auto& hook = ( *hooks )[ i ];
			if ( ( !hook.bound( ) && !hook.bind( *client, calls[i] - client->base, target, reinterpret_cast<std::uintptr_t>( &set_resource ) ) ) || !hook.set_enabled( true ) )
			{
				for ( auto& installed : *hooks ) ( void )installed.restore( );
				return;
			}
		}
		ready = true;
		velocity::debug::log( "gamma_runtime_ready" );
		std::fprintf( stderr, "[velocity] native gamma attached at two verified postprocess calls\n" );
	}
} // namespace features::world
