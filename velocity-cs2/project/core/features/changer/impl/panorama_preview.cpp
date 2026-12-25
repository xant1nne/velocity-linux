#include <core/features/changer/panorama_preview.hpp>
#include <core/features/misc/scoreboard_weapons.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace features::changer {
	namespace {
		// Verified against CS2 Linux build 10955 binaries:
		//   libpanorama.so           Build ID: 14d6a74f7b09c925f214947afe1393eee2c946ac
		//   librendersystemvulkan.so Build ID: ad05e53f958d692943ac47fae4180c24c0b17890
		namespace build_10955 {
			inline constexpr std::uintptr_t create_rt_rva = 0x3a4ca0;
			inline constexpr std::uintptr_t render_device_ptr_rva = 0x6c92a8;
			inline constexpr std::array<std::uintptr_t, 8> create_rt_callers{
				0x3a6e79, 0x3a6f4a, 0x3a7036, 0x3a71b3,
				0x3b5fa5, 0x3b69ed, 0x3bd227, 0x3bd245
			};
			inline constexpr std::uintptr_t get_device_specific_texture_rva = 0x5a9140;

			// CPanoramaRenderTarget layout (verified at 0x3a4d3a..0x3a5127 in libpanorama.so)
			inline constexpr std::size_t rt_name_flags_off = 0x0C;
			inline constexpr std::size_t rt_name_data_off = 0x10;
			inline constexpr std::size_t rt_flags_off = 0x18;
			inline constexpr std::size_t rt_color_binding_off = 0x98;
			inline constexpr std::size_t rt_pp_binding_off = 0xA0;
			inline constexpr std::size_t rt_uv_scale_x_off = 0xB0;
			inline constexpr std::size_t rt_uv_scale_y_off = 0xB4;

			// VulkanDeviceSpecificTexture_t layout (returned by 0x5a9140 at entry + 0x18)
			//   +0x18 (rbx+0x30): VkImage from CTextureVulkan+0xf8 (0x602030)
			//   +0x20 (rbx+0x38): VkFormat from CTextureVulkan+0x100
			//   +0x24 (rbx+0x3c): VkImageAspectFlags from 0x4da7b0
			//   +0x3C (rbx+0x54): int32 width
			//   +0x40 (rbx+0x58): int32 height
			inline constexpr std::size_t vk_tex_image_off = 0x18;
			inline constexpr std::size_t vk_tex_format_off = 0x20;
			inline constexpr std::size_t vk_tex_width_off = 0x3C;
			inline constexpr std::size_t vk_tex_height_off = 0x40;
		} // namespace build_10955

		struct captured_vk_surface {
			VkImage image{ VK_NULL_HANDLE };
			VkFormat format{ VK_FORMAT_UNDEFINED };
			int width{ };
			int height{ };
			float uv_x{ 1.0f };
			float uv_y{ 1.0f };
			std::uint64_t generation{ };
		};

		std::array<hooking::relative_call*, build_10955::create_rt_callers.size( )> g_rt_hooks{};
		std::atomic<bool> g_hooks_ready{ false };
		std::atomic<bool> g_panel_active{ false };
		std::atomic<std::uintptr_t> g_create_rt_orig{ 0 };
		std::atomic<std::uintptr_t> g_render_device_ptr_addr{ 0 };
		std::atomic<std::uintptr_t> g_get_device_tex_fn{ 0 };

		std::mutex g_state_mutex{};
		std::string g_active_texture_name{};
		std::uint64_t g_generation{ 0 };
		std::int16_t g_last_def{ -1 };
		int g_last_kit{ -2 };
		int g_last_seed{ -1 };
		float g_last_wear{ -1.0f };
		float g_rot_yaw{ 0.0f };
		float g_rot_pitch{ 0.0f };
		std::chrono::steady_clock::time_point g_last_rot_push{};
		std::chrono::steady_clock::time_point g_last_init_retry{};
		std::chrono::steady_clock::time_point g_last_spawn_retry{};
		captured_vk_surface g_captured{};

		// Render-thread owned non-owning Vulkan view wrapper
		std::shared_ptr<xdraw::texture> g_wrapped_tex{};
		VkImage g_wrapped_image{ VK_NULL_HANDLE };
		VkFormat g_wrapped_format{ VK_FORMAT_UNDEFINED };
		int g_wrapped_w{ 0 };
		int g_wrapped_h{ 0 };
		float g_wrapped_uv_x{ 1.0f };
		float g_wrapped_uv_y{ 1.0f };
		std::atomic<const char*> g_status{ "idle" };

		bool read_cbuffer_string( std::uintptr_t rt_base, char ( &out )[ 256 ] )
		{
			out[ 0 ] = '\0';
			const auto flags = memory::safe_read<std::uint32_t>( rt_base + build_10955::rt_name_flags_off );
			if ( !flags ) return false;

			std::uintptr_t str_addr = 0;
			if ( *flags & 0x40000000u )
			{
				str_addr = rt_base + build_10955::rt_name_data_off;
			}
			else if ( *flags & 0x3FFFFFFFu )
			{
				str_addr = memory::safe_read<std::uintptr_t>( rt_base + build_10955::rt_name_data_off ).value_or( 0 );
			}
			if ( !str_addr ) return false;

			const auto s = memory::read_string( str_addr, sizeof( out ) - 1 );
			if ( s.empty( ) ) return false;
			const auto len = std::min( s.size( ), sizeof( out ) - 1 );
			std::memcpy( out, s.data( ), len );
			out[ len ] = '\0';
			return true;
		}

		void inspect_render_target( void* render_target )
		{
			if ( !render_target ) return;
			std::string expected_name;
			std::uint64_t expected_gen = 0;
			{
				std::lock_guard lock( g_state_mutex );
				if ( g_active_texture_name.empty( ) ) return;
				expected_name = g_active_texture_name;
				expected_gen = g_generation;
			}

			char name[ 256 ]{};
			const auto base = reinterpret_cast<std::uintptr_t>( render_target );
			if ( !read_cbuffer_string( base, name ) ) return;
			if ( expected_name != name ) return;

			const auto rt_flags = memory::safe_read<std::uint32_t>( base + build_10955::rt_flags_off );
			const auto color_binding = memory::safe_read<std::uintptr_t>( base + build_10955::rt_color_binding_off );
			const auto pp_binding = memory::safe_read<std::uintptr_t>( base + build_10955::rt_pp_binding_off );
			if ( !rt_flags || !color_binding || !pp_binding ) return;

			const auto binding = ( ( *rt_flags & 0x2u ) && *pp_binding ) ? *pp_binding : *color_binding;
			if ( !binding ) return;

			const auto dev_ptr_addr = g_render_device_ptr_addr.load( std::memory_order_acquire );
			const auto get_tex_fn = g_get_device_tex_fn.load( std::memory_order_acquire );
			const auto render_device = dev_ptr_addr ? memory::safe_read<std::uintptr_t>( dev_ptr_addr ).value_or( 0 ) : 0;
			if ( !render_device || !get_tex_fn ) return;

			const auto get_tex = reinterpret_cast<std::uintptr_t ( * )( std::uintptr_t, std::uintptr_t, std::int8_t )>( get_tex_fn );
			const auto desc_addr = get_tex( render_device, binding, static_cast<std::int8_t>( -1 ) );
			if ( !desc_addr ) return;

			const auto alt_binding = ( binding == *color_binding ) ? *pp_binding : *color_binding;
			std::uintptr_t alt_img = 0;
			if ( alt_binding && alt_binding != binding )
			{
				if ( const auto alt_desc = get_tex( render_device, alt_binding, static_cast<std::int8_t>( -1 ) ) )
				{
					alt_img = memory::safe_read<std::uintptr_t>( alt_desc + build_10955::vk_tex_image_off ).value_or( 0 );
				}
			}

			const auto vk_image = memory::safe_read<VkImage>( desc_addr + build_10955::vk_tex_image_off );
			const auto vk_format = memory::safe_read<VkFormat>( desc_addr + build_10955::vk_tex_format_off );
			const auto width = memory::safe_read<std::int32_t>( desc_addr + build_10955::vk_tex_width_off );
			const auto height = memory::safe_read<std::int32_t>( desc_addr + build_10955::vk_tex_height_off );
			if ( !vk_image || !*vk_image || !vk_format || *vk_format == VK_FORMAT_UNDEFINED ||
				 !width || !height || *width <= 0 || *height <= 0 || *width > 8192 || *height > 8192 )
			{
				return;
			}

			float uv_x = memory::safe_read<float>( base + build_10955::rt_uv_scale_x_off ).value_or( 1.0f );
			float uv_y = memory::safe_read<float>( base + build_10955::rt_uv_scale_y_off ).value_or( 1.0f );
			if ( !std::isfinite( uv_x ) || uv_x <= 0.01f || uv_x > 1.0f ) uv_x = 1.0f;
			if ( !std::isfinite( uv_y ) || uv_y <= 0.01f || uv_y > 1.0f ) uv_y = 1.0f;

			{
				std::lock_guard lock( g_state_mutex );
				g_captured = { *vk_image, *vk_format, *width, *height, uv_x, uv_y, expected_gen };
			}
			g_status.store( "ready", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] captured layer=%s flags=0x%x img=0x%llx alt_img=0x%llx fmt=%d %dx%d uv=%.3f,%.3f",
				name, *rt_flags,
				static_cast<unsigned long long>( reinterpret_cast<std::uintptr_t>( *vk_image ) ),
				static_cast<unsigned long long>( alt_img ),
				static_cast<int>( *vk_format ), *width, *height, uv_x, uv_y );
		}

		void hk_create_render_targets( void* render_target )
		{
			const auto orig = g_create_rt_orig.load( std::memory_order_acquire );
			if ( orig )
			{
				reinterpret_cast<void ( * )( void* )>( orig )( render_target );
			}
			inspect_render_target( render_target );
		}

		bool verify_code_bytes( const memory::module& mod, std::uintptr_t rva, const char* pattern, std::size_t len )
		{
			const auto addr = mod.base + rva;
			const bool exec = std::any_of( mod.segments.begin( ), mod.segments.end( ), [&]( const auto& seg ) {
				return seg.executable && addr >= seg.begin && addr + len <= seg.end;
			} );
			if ( !exec ) return false;
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( addr ), len ), pattern, addr ) == addr;
		}
	} // namespace

	bool panorama_preview::initialize( )
	{
		if ( g_hooks_ready.load( std::memory_order_acquire ) )
		{
			return true;
		}
		const auto now = std::chrono::steady_clock::now( );
		{
			std::lock_guard lock( g_state_mutex );
			if ( now < g_last_init_retry ) return false;
			g_last_init_retry = now + std::chrono::seconds( 2 );
		}

		const auto pan = memory::find_module( "libpanorama.so" );
		const auto vk = memory::find_module( "librendersystemvulkan.so" );
		if ( !pan || !vk )
		{
			g_status.store( "waiting modules", std::memory_order_release );
			return false;
		}

		// Validate exact prologues before hooking/calling anything
		if ( !verify_code_bytes( *pan, build_10955::create_rt_rva,
								 "55 31 c0 b9 0e 00 00 00 48 89 e5 41 57", 13 ) ||
			 !verify_code_bytes( *vk, build_10955::get_device_specific_texture_rva,
								 "55 48 89 e5 41 57 49 89 ff 41 56 41 89 d6", 14 ) )
		{
			g_status.store( "build mismatch", std::memory_order_release );
			return false;
		}

		const auto target_va = pan->base + build_10955::create_rt_rva;
		g_create_rt_orig.store( target_va, std::memory_order_release );
		g_render_device_ptr_addr.store( pan->base + build_10955::render_device_ptr_rva, std::memory_order_release );
		g_get_device_tex_fn.store( vk->base + build_10955::get_device_specific_texture_rva, std::memory_order_release );

		std::size_t bound_count = 0;
		for ( std::size_t i = 0; i < build_10955::create_rt_callers.size( ); ++i )
		{
			if ( !g_rt_hooks[ i ] ) g_rt_hooks[ i ] = new hooking::relative_call;
			if ( g_rt_hooks[ i ]->bind( *pan, build_10955::create_rt_callers[ i ], target_va,
										reinterpret_cast<std::uintptr_t>( &hk_create_render_targets ) ) &&
				 g_rt_hooks[ i ]->set_enabled( true ) )
			{
				++bound_count;
			}
		}

		if ( bound_count == 0 )
		{
			g_status.store( "hook failed", std::memory_order_release );
			return false;
		}

		g_hooks_ready.store( true, std::memory_order_release );
		g_status.store( "waiting skin", std::memory_order_release );
		velocity::debug::log( "[panorama_preview] initialized (%zu/%zu hooks)", bound_count, build_10955::create_rt_callers.size( ) );
		return true;
	}

	void panorama_preview::request( std::int16_t def_index, int paint_kit_id, int seed, float wear )
	{
		if ( def_index <= 0 ) return;
		if ( !initialize( ) ) return;

		std::uint64_t gen = 0;
		std::string tex_name;
		bool reuse_panel = false;
		float yaw = 0.0f, pitch = 0.0f;
		const auto now = std::chrono::steady_clock::now( );
		{
			std::lock_guard lock( g_state_mutex );
			const bool same_item = ( def_index == g_last_def && paint_kit_id == g_last_kit &&
									 seed == g_last_seed && std::abs( wear - g_last_wear ) < 0.0005f );
			if ( same_item )
			{
				if ( g_captured.image != VK_NULL_HANDLE || now < g_last_spawn_retry )
				{
					return;
				}
			}
			g_last_spawn_retry = now + std::chrono::milliseconds( 1500 );
			g_last_def = def_index;
			g_last_kit = paint_kit_id;
			g_last_seed = seed;
			g_last_wear = wear;
			yaw = g_rot_yaw;
			pitch = g_rot_pitch;
			if ( !g_active_texture_name.empty( ) && g_captured.image != VK_NULL_HANDLE )
			{
				reuse_panel = true;
				tex_name = g_active_texture_name;
			}
			else
			{
				gen = ++g_generation;
				tex_name = "velocity_p3d_" + std::to_string( gen );
				g_active_texture_name = tex_name;
				g_captured = {};
			}
		}

		g_panel_active.store( true, std::memory_order_release );
		if ( !reuse_panel )
		{
			g_status.store( "loading 3D...", std::memory_order_release );
		}

		char js[ 4096 ]{};
		std::snprintf( js, sizeof( js ),
			"(function(){try{"
			"var root=$.GetContextPanel();"
			"if(!root)return;"
			"var id=InventoryAPI.GetFauxItemIDFromDefAndPaintIndex(%d,%d);"
			"if(!id)return;"
			"function getWeaponCam(itemId){"
			"var dn='';try{dn=InventoryAPI.GetItemDefinitionName(itemId);}catch(e){}"
			"var m={weapon_awp:'7',weapon_aug:'3',weapon_sg556:'4',weapon_ssg08:'6',weapon_ak47:'4',"
			"weapon_m4a1_silencer:'6',weapon_famas:'4',weapon_g3sg1:'5',weapon_galilar:'3',weapon_m4a1:'4',"
			"weapon_scar20:'5',weapon_mp5sd:'3',weapon_xm1014:'4',weapon_m249:'6',weapon_ump45:'3',"
			"weapon_bizon:'3',weapon_mag7:'3',weapon_nova:'5',weapon_sawedoff:'3',weapon_negev:'5',"
			"weapon_usp_silencer:'2',weapon_elite:'2',weapon_tec9:'2',weapon_revolver:'2',weapon_c4:'3',weapon_taser:'0'};"
			"if(m[dn]!==undefined)return m[dn];"
			"if(dn.indexOf('weapon_knife')===0||dn==='weapon_bayonet')return '2';"
			"var cat='';try{cat=InventoryAPI.GetLoadoutCategory(itemId);}catch(e){}"
			"if(cat==='secondary')return '0';if(cat==='smg')return '2';return '3';}"
			"var existing=root.FindChildTraverse('velocity_p3d_panel');"
			"if(existing&&existing.IsValid()){"
			"try{existing.SetReadyForDisplay(false);existing.SetActiveItem(0);existing.SetItemItemId(id,'');"
			"existing.SetRotation(%.2f,%.2f,0.0);existing.FireEntityInput('item','SetAngles','%.2f %.2f 0');"
			"existing.SetReadyForDisplay(true);"
			"if(typeof existing.TransitionToCamera==='function')existing.TransitionToCamera('cam_'+getWeaponCam(id),0);}catch(e){}"
			"return;}"
			"var old=root.FindChildTraverse('velocity_p3d_container');"
			"if(old&&old.IsValid()){try{old.DeleteAsync(0.0);}catch(e){}}"
			"var mapName='';"
			"try{if(typeof GameInterfaceAPI!=='undefined'&&typeof GameInterfaceAPI.GetSettingString==='function'){"
			"mapName=GameInterfaceAPI.GetSettingString('ui_inspect_bkgnd_map');"
			"if(!mapName||mapName==='mainmenu')mapName=GameInterfaceAPI.GetSettingString('ui_mainmenu_bkgnd_movie');}}catch(e){}"
			"if(!mapName||mapName==='mainmenu')mapName='de_mirage';"
			"if(!mapName.endsWith('_vanity'))mapName=mapName+'_vanity';"
			"var c=$.CreatePanel('Panel',root,'velocity_p3d_container',{"
			"hittest:false,"
			"style:'position: 0px 0px 0px; align: start start; width: 1280px; height: 512px; opacity: 0.02; z-index: -99999;'"
			"});"
			"if(!c)return;"
			"c.hittest=false;c.hittestchildren=false;"
			"var p=$.CreatePanel('MapItemPreviewPanel',c,'velocity_p3d_panel',{"
			"'require-composition-layer':'true',"
			"'composition-layer-texture-name':'%s',"
			"'transparent-background':'false',"
			"'disable-depth-of-field':'true',"
			"hide_while_waiting_for_composite_materials:'true',"
			"'pin-fov':'vertical',camera:'cam_default',player:'true',map:mapName,initial_entity:'item',"
			"mouse_rotate:'false',panzoom_enabled:'true',rotation_limit_x:'360',rotation_limit_y:'90',auto_recenter:false,"
			"style:'width: 100%%; height: 100%%; opacity: 1.0;'"
			"});"
			"if(!p)return;"
			"p.hittest=false;p.hittestchildren=false;"
			"try{if(typeof p.SetRenderInterval==='function')p.SetRenderInterval(1);}catch(e){}"
			"try{p.SetHideStaticGeometry(true);p.SetHideParticles(true);p.SetTransparentBackground(true);}catch(e){}"
			"try{p.SetReadyForDisplay(false);}catch(e){}"
			"try{p.SetActiveItem(0);p.SetItemItemId(id,'');"
			"p.SetRotation(%.2f,%.2f,0.0);p.FireEntityInput('item','SetAngles','%.2f %.2f 0');"
			"p.SetReadyForDisplay(true);}catch(e){$.Msg('[p3d] err: '+e);}"
			"try{if(typeof p.TransitionToCamera==='function')p.TransitionToCamera('cam_'+getWeaponCam(id),0);}catch(e){}"
			"try{$.Schedule(0.25,function(){try{if(!p||!p.IsValid())return;"
			"p.SetHideStaticGeometry(true);p.SetHideParticles(true);p.SetTransparentBackground(true);"
			"p.SetItemItemId(id,'');p.SetReadyForDisplay(true);"
			"if(typeof p.TransitionToCamera==='function')p.TransitionToCamera('cam_'+getWeaponCam(id),0);"
			"}catch(e){}});}catch(e){}"
			"}catch(e){}})();",
			static_cast<int>( def_index ), std::max( 0, paint_kit_id ),
			yaw, pitch, pitch, yaw,
			tex_name.c_str( ), yaw, pitch, pitch, yaw );

		velocity::game::panorama_scripts::enqueue_main_menu( js );
	}

	void panorama_preview::set_rotation( float yaw_deg, float pitch_deg )
	{
		const auto now = std::chrono::steady_clock::now( );
		{
			std::lock_guard lock( g_state_mutex );
			g_rot_yaw = yaw_deg;
			g_rot_pitch = std::clamp( pitch_deg, -85.0f, 85.0f );
			if ( g_active_texture_name.empty( ) || now - g_last_rot_push < std::chrono::milliseconds( 32 ) )
			{
				return;
			}
			g_last_rot_push = now;
		}

		char js[ 384 ]{};
		const float clamped_pitch = std::clamp( pitch_deg, -85.0f, 85.0f );
		std::snprintf( js, sizeof( js ),
			"(function(){try{var r=$.GetContextPanel();if(!r)return;"
			"var p=r.FindChildTraverse('velocity_p3d_panel');"
			"if(p&&p.IsValid()){try{if(typeof p.SetRotation==='function')p.SetRotation(%.2f,%.2f,0.0);}catch(e){}"
			"try{if(typeof p.SetSceneAngles==='function')p.SetSceneAngles(%.2f,%.2f,0.0,true);}catch(e){}}}catch(e){}})();",
			yaw_deg, clamped_pitch, clamped_pitch, yaw_deg );
		velocity::game::panorama_scripts::enqueue_main_menu( js );
	}

	void panorama_preview::close( )
	{
		if ( !g_panel_active.load( std::memory_order_acquire ) )
		{
			return;
		}
		g_panel_active.store( false, std::memory_order_release );
		bool had_active = false;
		{
			std::lock_guard lock( g_state_mutex );
			had_active = !g_active_texture_name.empty( );
			g_active_texture_name.clear( );
			g_last_def = -1;
			g_last_kit = -2;
			g_captured = {};
		}
		if ( had_active )
		{
			velocity::game::panorama_scripts::enqueue_main_menu(
				"(function(){try{var r=$.GetContextPanel();if(!r)return;"
				"var c=r.FindChildTraverse('velocity_p3d_container');"
				"if(c&&c.IsValid())c.DeleteAsync(0.0);}catch(e){}})();" );
		}
	}

	panorama_preview_frame panorama_preview::get_frame( )
	{
		captured_vk_surface snap{};
		{
			std::lock_guard lock( g_state_mutex );
			snap = g_captured;
		}
		if ( !snap.image || snap.width <= 0 || snap.height <= 0 )
		{
			if ( g_wrapped_tex )
			{
				xdraw::wait_renderer_idle( );
				reset_render_resources( );
			}
			return {};
		}
		if ( !g_wrapped_tex || g_wrapped_image != snap.image || g_wrapped_format != snap.format ||
			 g_wrapped_w != snap.width || g_wrapped_h != snap.height )
		{
			if ( g_wrapped_tex )
			{
				xdraw::wait_renderer_idle( );
				g_wrapped_tex.reset( );
			}
			g_wrapped_tex = xdraw::wrap_external_image( snap.image, snap.format, snap.width, snap.height, VK_FILTER_LINEAR, false );
			velocity::debug::log( "[panorama_preview] wrap_external_image %s img=0x%llx fmt=%d %dx%d",
				g_wrapped_tex ? "OK" : "FAILED",
				static_cast<unsigned long long>( reinterpret_cast<std::uintptr_t>( snap.image ) ),
				static_cast<int>( snap.format ), snap.width, snap.height );
			g_wrapped_image = snap.image;
			g_wrapped_format = snap.format;
			g_wrapped_w = snap.width;
			g_wrapped_h = snap.height;
		}
		g_wrapped_uv_x = snap.uv_x;
		g_wrapped_uv_y = snap.uv_y;
		if ( !g_wrapped_tex ) return {};
		return { g_wrapped_tex, snap.width, snap.height, snap.uv_x, snap.uv_y };
	}

	VkImage panorama_preview::active_image( ) const
	{
		return g_panel_active.load( std::memory_order_acquire ) ? g_wrapped_image : VK_NULL_HANDLE;
	}

	const char* panorama_preview::status_text( ) const
	{
		return g_status.load( std::memory_order_acquire );
	}

	void panorama_preview::reset_render_resources( )
	{
		g_wrapped_tex.reset( );
		g_wrapped_image = VK_NULL_HANDLE;
		g_wrapped_format = VK_FORMAT_UNDEFINED;
		g_wrapped_w = 0;
		g_wrapped_h = 0;
	}

} // namespace features::changer
