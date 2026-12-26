#include <core/features/changer/panorama_preview.hpp>
#include <core/features/misc/scoreboard_weapons.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace features::changer {
	namespace {
		// Signature-based resolution for CS2 Linux Panorama RT capture (verified on build 10955:
		//   libpanorama.so           Build ID: 14d6a74f7b09c925f214947afe1393eee2c946ac
		//   librendersystemvulkan.so Build ID: ad05e53f958d692943ac47fae4180c24c0b17890)
		namespace sigs {
			// CPanoramaRenderTarget::CreateRenderTargets in libpanorama.so
			inline constexpr const char* create_rt_pattern =
				"55 31 c0 b9 0e 00 00 00 48 89 e5 41 57 48 8d 95 ? ? ? ? "
				"41 56 41 55 41 54 53 48 89 fb 48 89 d7 48 81 ec ? ? ? ? "
				"f3 0f 2c 53 ? f3 48 ab f3 0f 2c 4b ?";

			// Inside CreateRenderTargets:
			//   mov rsi, [rbx + rt_color_binding_off]
			//   lea r12, [rip + disp32]  ; &g_pRenderDevice
			//   test rsi, rsi
			inline constexpr const char* create_rt_device_ref_pattern =
				"48 8b b3 ? ? ? ? 4c 8d 25 ? ? ? ? 48 85 f6 0f 84 ? ? ? ? 49 8b 3c 24 48 8b 07 ff 90";

			// CRenderDeviceVulkan::GetDeviceSpecificTexture in librendersystemvulkan.so
			inline constexpr const char* get_device_tex_pattern =
				"55 48 89 e5 41 57 49 89 ff 41 56 41 89 d6 41 55 49 89 f5 "
				"41 54 53 48 8d 9f ? ? ? ? 48 83 ec ? e8 ? ? ? ? 49 3b 87 ? ? ? ? 0f 84";

			// Inner RB-tree stride verification inside GetDeviceSpecificTexture (entry size 0x68)
			inline constexpr const char* get_device_tex_verify_pattern =
				"4c 6b e0 68 4a 8d 14 26 48 8b 42 10 49 39 c5 0f 82";
		} // namespace sigs

		struct rt_layout {
			// CPanoramaRenderTarget layout (defaults verified on build 10955; color/uv offsets also extracted dynamically)
			std::size_t name_flags_off{ 0x0C };
			std::size_t name_data_off{ 0x10 };
			std::size_t flags_off{ 0x18 };
			std::size_t ext_handle_off{ 0x88 };
			std::size_t ext_binding_off{ 0x90 };
			std::size_t color_binding_off{ 0x98 };
			std::size_t pp_binding_off{ 0xA0 };
			std::size_t uv_scale_x_off{ 0xB0 };
			std::size_t uv_scale_y_off{ 0xB4 };

			// VulkanDeviceSpecificTexture_t layout (returned by GetDeviceSpecificTexture at entry + 0x18)
			std::size_t vk_tex_image_off{ 0x18 };
			std::size_t vk_tex_format_off{ 0x20 };
			std::size_t vk_tex_width_off{ 0x3C };
			std::size_t vk_tex_height_off{ 0x40 };
		};

		struct captured_vk_surface {
			VkImage image{ VK_NULL_HANDLE };
			VkFormat format{ VK_FORMAT_UNDEFINED };
			int width{ };
			int height{ };
			float uv_x{ 1.0f };
			float uv_y{ 1.0f };
			std::uint64_t generation{ };
		};

		std::vector<hooking::relative_call*> g_rt_hooks{};
		rt_layout g_layout{};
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
		int g_last_context_in_game{ -1 };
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
			const auto flags = memory::safe_read<std::uint32_t>( rt_base + g_layout.name_flags_off );
			if ( !flags ) return false;

			std::uintptr_t str_addr = 0;
			if ( *flags & 0x40000000u )
			{
				str_addr = rt_base + g_layout.name_data_off;
			}
			else if ( *flags & 0x3FFFFFFFu )
			{
				str_addr = memory::safe_read<std::uintptr_t>( rt_base + g_layout.name_data_off ).value_or( 0 );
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

			const auto rt_flags = memory::safe_read<std::uint32_t>( base + g_layout.flags_off );
			const auto ext_handle = memory::safe_read<std::uintptr_t>( base + g_layout.ext_handle_off );
			const auto ext_binding = memory::safe_read<std::uintptr_t>( base + g_layout.ext_binding_off );
			const auto color_binding = memory::safe_read<std::uintptr_t>( base + g_layout.color_binding_off );
			const auto pp_binding = memory::safe_read<std::uintptr_t>( base + g_layout.pp_binding_off );
			if ( !rt_flags || !color_binding ) return;

			const auto binding = ( ext_handle && *ext_handle && ext_binding && *ext_binding )
									 ? *ext_binding
									 : *color_binding;
			if ( !binding ) return;

			const auto dev_ptr_addr = g_render_device_ptr_addr.load( std::memory_order_acquire );
			const auto get_tex_fn = g_get_device_tex_fn.load( std::memory_order_acquire );
			const auto render_device = dev_ptr_addr ? memory::safe_read<std::uintptr_t>( dev_ptr_addr ).value_or( 0 ) : 0;
			if ( !render_device || !get_tex_fn ) return;

			const auto get_tex = reinterpret_cast<std::uintptr_t ( * )( std::uintptr_t, std::uintptr_t, std::int8_t )>( get_tex_fn );
			const auto desc_addr = get_tex( render_device, binding, static_cast<std::int8_t>( -1 ) );
			if ( !desc_addr ) return;

			std::uintptr_t pp_img = 0;
			if ( pp_binding && *pp_binding && *pp_binding != binding )
			{
				if ( const auto pp_desc = get_tex( render_device, *pp_binding, static_cast<std::int8_t>( -1 ) ) )
				{
					pp_img = memory::safe_read<std::uintptr_t>( pp_desc + g_layout.vk_tex_image_off ).value_or( 0 );
				}
			}

			const auto vk_image = memory::safe_read<VkImage>( desc_addr + g_layout.vk_tex_image_off );
			const auto vk_format = memory::safe_read<VkFormat>( desc_addr + g_layout.vk_tex_format_off );
			const auto width = memory::safe_read<std::int32_t>( desc_addr + g_layout.vk_tex_width_off );
			const auto height = memory::safe_read<std::int32_t>( desc_addr + g_layout.vk_tex_height_off );
			if ( !vk_image || !*vk_image || !vk_format || *vk_format == VK_FORMAT_UNDEFINED ||
				 !width || !height || *width <= 0 || *height <= 0 || *width > 8192 || *height > 8192 )
			{
				return;
			}

			float uv_x = memory::safe_read<float>( base + g_layout.uv_scale_x_off ).value_or( 1.0f );
			float uv_y = memory::safe_read<float>( base + g_layout.uv_scale_y_off ).value_or( 1.0f );
			if ( !std::isfinite( uv_x ) || uv_x <= 0.01f || uv_x > 1.0f ) uv_x = 1.0f;
			if ( !std::isfinite( uv_y ) || uv_y <= 0.01f || uv_y > 1.0f ) uv_y = 1.0f;

			{
				std::lock_guard lock( g_state_mutex );
				g_captured = { *vk_image, *vk_format, *width, *height, uv_x, uv_y, expected_gen };
			}
			g_status.store( "ready", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] captured layer=%s flags=0x%x color_img=0x%llx pp_img=0x%llx fmt=%d %dx%d uv=%.3f,%.3f",
				name, *rt_flags,
				static_cast<unsigned long long>( reinterpret_cast<std::uintptr_t>( *vk_image ) ),
				static_cast<unsigned long long>( pp_img ),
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

		bool in_module_segment( const memory::module& mod, std::uintptr_t addr, std::size_t size,
								bool require_exec, bool require_write )
		{
			return std::any_of( mod.segments.begin( ), mod.segments.end( ), [&]( const auto& seg ) {
				if ( require_exec && !seg.executable ) return false;
				if ( require_write && !seg.writable ) return false;
				if ( !seg.readable ) return false;
				return addr >= seg.begin && addr + size <= seg.end;
			} );
		}

		std::vector<std::uintptr_t> find_direct_callers( const memory::module& mod, std::uintptr_t target_va )
		{
			std::vector<std::uintptr_t> caller_rvas{};
			for ( const auto& seg : mod.segments )
			{
				if ( !seg.executable || !seg.readable || seg.end <= seg.begin + 5 ) continue;
				const auto* bytes = reinterpret_cast<const std::uint8_t*>( seg.begin );
				const std::size_t len = seg.end - seg.begin;
				for ( std::size_t i = 0; i + 5 <= len; ++i )
				{
					if ( bytes[ i ] != 0xE8 ) continue;
					std::int32_t rel = 0;
					std::memcpy( &rel, bytes + i + 1, sizeof( rel ) );
					const std::uintptr_t site_va = seg.begin + i;
					const std::uintptr_t decoded = site_va + 5 + static_cast<std::intptr_t>( rel );
					if ( decoded == target_va )
					{
						caller_rvas.push_back( site_va - mod.base );
					}
				}
			}
			return caller_rvas;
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

		const auto create_rt_hits = memory::find_patterns( *pan, sigs::create_rt_pattern );
		if ( create_rt_hits.size( ) != 1 )
		{
			g_status.store( "sig mismatch: create_rt", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] init failed: create_rt_pattern hits=%zu (libpanorama build=%s)",
				create_rt_hits.size( ), pan->build_id.c_str( ) );
			return false;
		}
		const std::uintptr_t target_va = create_rt_hits[ 0 ];

		if ( !in_module_segment( *pan, target_va, 0x180, true, false ) )
		{
			g_status.store( "sig range error", std::memory_order_release );
			return false;
		}
		const auto ref_va = memory::resolve_in_bytes(
			std::span( reinterpret_cast<const std::byte*>( target_va ), 0x180 ),
			sigs::create_rt_device_ref_pattern, target_va );
		if ( !ref_va )
		{
			g_status.store( "sig mismatch: dev_ref", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] init failed: device ref pattern missing inside create_rt+0x%llx (build=%s)",
				static_cast<unsigned long long>( target_va - pan->base ), pan->build_id.c_str( ) );
			return false;
		}

		const auto color_off = memory::safe_read<std::uint32_t>( ref_va + 3 );
		const auto rip_disp = memory::safe_read<std::int32_t>( ref_va + 10 );
		if ( !color_off || !rip_disp || *color_off < 0x20 || *color_off > 0x400 || ( *color_off % 8 ) != 0 )
		{
			g_status.store( "layout mismatch", std::memory_order_release );
			return false;
		}
		const std::uintptr_t render_device_ptr_va = ( ref_va + 7 ) + 7 + static_cast<std::intptr_t>( *rip_disp );
		if ( !in_module_segment( *pan, render_device_ptr_va, sizeof( std::uintptr_t ), false, true ) )
		{
			g_status.store( "dev ptr invalid", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] init failed: render_device_ptr=0x%llx outside RW segment",
				static_cast<unsigned long long>( render_device_ptr_va - pan->base ) );
			return false;
		}

		const auto get_tex_hits = memory::find_patterns( *vk, sigs::get_device_tex_pattern );
		if ( get_tex_hits.size( ) != 1 )
		{
			g_status.store( "sig mismatch: get_tex", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] init failed: get_device_tex_pattern hits=%zu (librendersystemvulkan build=%s)",
				get_tex_hits.size( ), vk->build_id.c_str( ) );
			return false;
		}
		const std::uintptr_t get_tex_va = get_tex_hits[ 0 ];
		if ( !in_module_segment( *vk, get_tex_va, 0x100, true, false ) ||
			 !memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( get_tex_va ), 0x100 ),
										sigs::get_device_tex_verify_pattern, get_tex_va ) )
		{
			g_status.store( "sig verify: get_tex", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] init failed: get_device_tex RB-tree verification failed at +0x%llx (build=%s)",
				static_cast<unsigned long long>( get_tex_va - vk->base ), vk->build_id.c_str( ) );
			return false;
		}

		const auto caller_rvas = find_direct_callers( *pan, target_va );
		if ( caller_rvas.empty( ) || caller_rvas.size( ) > 64 )
		{
			g_status.store( "callers not found", std::memory_order_release );
			velocity::debug::log( "[panorama_preview] init failed: discovered %zu callers for create_rt+0x%llx",
				caller_rvas.size( ), static_cast<unsigned long long>( target_va - pan->base ) );
			return false;
		}

		// Update dynamic field offsets verified from CreateRenderTargets instructions
		g_layout.color_binding_off = *color_off;
		g_layout.ext_handle_off = *color_off - 0x10;
		g_layout.ext_binding_off = *color_off - 0x08;
		g_layout.pp_binding_off = *color_off + 0x08;

		// Extract uv_scale_x/y offsets from the two movss [rbx + disp32], xmm0 stores following ref_va
		if ( in_module_segment( *pan, ref_va, 0x80, true, false ) )
		{
			const auto uv_x_ins = memory::resolve_in_bytes(
				std::span( reinterpret_cast<const std::byte*>( ref_va ), 0x60 ),
				"f3 0f 11 83 ? ? ? ?", ref_va );
			if ( uv_x_ins )
			{
				const auto uv_y_ins = memory::resolve_in_bytes(
					std::span( reinterpret_cast<const std::byte*>( uv_x_ins + 8 ), 0x30 ),
					"f3 0f 11 83 ? ? ? ?", uv_x_ins + 8 );
				const auto ux = memory::safe_read<std::uint32_t>( uv_x_ins + 4 );
				const auto uy = uv_y_ins ? memory::safe_read<std::uint32_t>( uv_y_ins + 4 ) : std::nullopt;
				if ( ux && uy && *uy == *ux + 4 && *ux >= 0x40 && *ux <= 0x400 )
				{
					g_layout.uv_scale_x_off = *ux;
					g_layout.uv_scale_y_off = *uy;
				}
			}
		}

		g_create_rt_orig.store( target_va, std::memory_order_release );
		g_render_device_ptr_addr.store( render_device_ptr_va, std::memory_order_release );
		g_get_device_tex_fn.store( get_tex_va, std::memory_order_release );

		std::vector<hooking::relative_call*> bound_hooks{};
		bound_hooks.reserve( caller_rvas.size( ) );
		for ( const auto rva : caller_rvas )
		{
			auto* hook = new hooking::relative_call;
			if ( hook->bind( *pan, rva, target_va, reinterpret_cast<std::uintptr_t>( &hk_create_render_targets ) ) &&
				 hook->set_enabled( true ) )
			{
				bound_hooks.push_back( hook );
			}
			else
			{
				delete hook;
			}
		}

		if ( bound_hooks.empty( ) )
		{
			g_status.store( "hook failed", std::memory_order_release );
			return false;
		}

		g_rt_hooks = std::move( bound_hooks );
		g_hooks_ready.store( true, std::memory_order_release );
		g_status.store( "waiting skin", std::memory_order_release );
		velocity::debug::log(
			"[panorama_preview] initialized (%zu/%zu callers) pan_build=%s create_rt=+0x%llx dev_ptr=+0x%llx "
			"color_off=+0x%zx uv_off=+0x%zx/+0x%zx vk_build=%s get_tex=+0x%llx",
			g_rt_hooks.size( ), caller_rvas.size( ), pan->build_id.c_str( ),
			static_cast<unsigned long long>( target_va - pan->base ),
			static_cast<unsigned long long>( render_device_ptr_va - pan->base ),
			g_layout.color_binding_off, g_layout.uv_scale_x_off, g_layout.uv_scale_y_off,
			vk->build_id.c_str( ), static_cast<unsigned long long>( get_tex_va - vk->base ) );
		return true;
	}

	void panorama_preview::request( std::int16_t def_index, int paint_kit_id, int seed, float wear )
	{
		if ( def_index <= 0 ) return;
		if ( !initialize( ) ) return;

		std::uint64_t gen = 0;
		std::uint64_t req_seq = 0;
		std::string tex_name;
		bool reuse_panel = false;
		float yaw = 0.0f, pitch = 0.0f;
		const auto now = std::chrono::steady_clock::now( );
		const auto lp = velocity::game::latest_local_player( );
		const int ctx_in_game = ( lp.has_value( ) && lp->team >= 1 ) ? 1 : 0;
		{
			std::lock_guard lock( g_state_mutex );
			const bool context_changed = ( g_last_context_in_game != -1 && g_last_context_in_game != ctx_in_game );
			if ( context_changed )
			{
				g_active_texture_name.clear( );
				g_captured = {};
			}
			g_last_context_in_game = ctx_in_game;
			const bool same_item = !context_changed &&
								   ( def_index == g_last_def && paint_kit_id == g_last_kit &&
									 seed == g_last_seed && std::abs( wear - g_last_wear ) < 0.0005f );
			if ( same_item )
			{
				if ( g_captured.image != VK_NULL_HANDLE || now < g_last_spawn_retry )
				{
					return;
				}
			}
			if ( def_index != g_last_def )
			{
				g_rot_yaw = 0.0f;
				g_rot_pitch = 0.0f;
			}
			g_last_spawn_retry = now + std::chrono::milliseconds( 1500 );
			g_last_def = def_index;
			g_last_kit = paint_kit_id;
			g_last_seed = seed;
			g_last_wear = wear;
			yaw = g_rot_yaw;
			pitch = g_rot_pitch;
			req_seq = ++g_generation;
			if ( !g_active_texture_name.empty( ) && g_captured.image != VK_NULL_HANDLE )
			{
				reuse_panel = true;
				tex_name = g_active_texture_name;
			}
			else
			{
				gen = req_seq;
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
		velocity::debug::log( "[panorama_preview] request def=%d paint=%d reuse=%d seq=%llu",
			static_cast<int>( def_index ), std::max( 0, paint_kit_id ), reuse_panel ? 1 : 0,
			static_cast<unsigned long long>( req_seq ) );

		char js[ 6144 ]{};
		std::snprintf( js, sizeof( js ),
			"(function(){try{"
			"var root=$.GetContextPanel();"
			"if(!root)return;"
			"var id=InventoryAPI.GetFauxItemIDFromDefAndPaintIndex(%d,%d);"
			"if(!id)return;"
			"function getItemScene(itemId){"
			"var dn='',cat='';"
			"try{dn=InventoryAPI.GetItemDefinitionName(itemId);}catch(e){}"
			"try{cat=InventoryAPI.GetLoadoutCategory(itemId);}catch(e){}"
			"if(cat==='clothing'||cat==='clothing_hands')return{slot:7,cam:'gloves'};"
			"if(cat==='melee'||dn.indexOf('weapon_knife')===0||dn==='weapon_bayonet')return{slot:8,cam:'melee'};"
			"var m={weapon_awp:'7',weapon_aug:'3',weapon_sg556:'4',weapon_ssg08:'6',weapon_ak47:'4',"
			"weapon_m4a1_silencer:'6',weapon_famas:'4',weapon_g3sg1:'5',weapon_galilar:'3',weapon_m4a1:'4',"
			"weapon_scar20:'5',weapon_mp5sd:'3',weapon_xm1014:'4',weapon_m249:'6',weapon_ump45:'3',"
			"weapon_bizon:'3',weapon_mag7:'3',weapon_nova:'5',weapon_sawedoff:'3',weapon_negev:'5',"
			"weapon_usp_silencer:'2',weapon_elite:'2',weapon_tec9:'2',weapon_revolver:'2',weapon_c4:'3',weapon_taser:'0'};"
			"if(m[dn]!==undefined)return{slot:0,cam:m[dn]};"
			"if(cat==='secondary')return{slot:0,cam:'0'};"
			"if(cat==='smg')return{slot:0,cam:'2'};"
			"return{slot:0,cam:'3'};}"
			"function setupLights(panel,slotIdx){try{for(var i=0;i<=10;i++){"
			"var mod=i===0?'':String(i);"
			"panel.FireEntityInput('light_item'+mod,i===slotIdx?'Enable':'Disable');"
			"panel.FireEntityInput('light_item_new'+mod,'Disable');}"
			"panel.FireEntityInput('sun','SetLightBrightness','1.25');}catch(e){}}"
			"var sc=getItemScene(id);"
			"var existing=root.FindChildTraverse('velocity_p3d_panel');"
			"if(existing&&existing.IsValid()){"
			"try{var prevDef=existing.Data().velDef||0;var prevSlot=existing.Data().velSlot;"
			"existing.Data().velSeq=%llu;existing.Data().velItemId=id;existing.Data().velDef=%d;existing.Data().velSlot=sc.slot;"
			"if(typeof existing.RemoveItemModel==='function')existing.RemoveItemModel();"
			"if(prevSlot!==sc.slot){existing.SetActiveItem(sc.slot);setupLights(existing,sc.slot);}"
			"existing.SetItemItemId(id,'');"
			"existing.SetRotation(%.2f,%.2f,0.0);"
			"if((prevDef!==%d||prevSlot!==sc.slot)&&typeof existing.TransitionToCamera==='function')existing.TransitionToCamera('cam_'+sc.cam,0);}catch(e){}"
			"return;}"
			"var old=root.FindChildTraverse('velocity_p3d_container');"
			"if(old&&old.IsValid()){try{old.DeleteAsync(0.0);}catch(e){}}"
			"var mapName='de_mirage_vanity';"
			"var c=$.CreatePanel('Panel',root,'velocity_p3d_container',{"
			"hittest:false,"
			"style:'position: 0px 0px 0px; horizontal-align: left; vertical-align: top; width: 1920px; height: 768px; opacity: 0.01; z-index: -99999;'"
			"});"
			"if(!c)return;"
			"c.hittest=false;c.hittestchildren=false;"
			"var p=$.CreatePanel('MapItemPreviewPanel',c,'velocity_p3d_panel',{"
			"'require-composition-layer':'true',"
			"'composition-layer-texture-name':'%s',"
			"'transparent-background':'false',"
			"'disable-depth-of-field':'true',"
			"'antialias':'true',"
			"'pin-fov':'vertical',camera:'cam_'+sc.cam,player:'true',map:mapName,initial_entity:'item',"
			"mouse_rotate:'false',panzoom_enabled:'true',rotation_limit_x:'360',rotation_limit_y:'90',auto_recenter:false,"
			"style:'width: 100%%; height: 100%%; opacity: 1.0;'"
			"});"
			"if(!p)return;"
			"p.hittest=false;p.hittestchildren=false;"
			"p.Data().velSeq=%llu;p.Data().velItemId=id;p.Data().velDef=%d;p.Data().velSlot=sc.slot;"
			"try{if(typeof p.SetRenderInterval==='function')p.SetRenderInterval(1);}catch(e){}"
			"try{p.SetHideStaticGeometry(true);p.SetHideParticles(true);p.SetTransparentBackground(true);}catch(e){}"
			"try{p.SetActiveItem(sc.slot);p.SetItemItemId(id,'');setupLights(p,sc.slot);"
			"p.SetRotation(%.2f,%.2f,0.0);p.FireEntityInput('item','SetAngles','%.2f %.2f 0');"
			"p.SetReadyForDisplay(true);}catch(e){$.Msg('[p3d] err: '+e);}"
			"try{if(typeof p.TransitionToCamera==='function')p.TransitionToCamera('cam_'+sc.cam,0);}catch(e){}"
			"function settle(){try{if(!p||!p.IsValid())return;"
			"var curId=p.Data().velItemId||id;var curSc=getItemScene(curId);"
			"p.SetHideStaticGeometry(true);p.SetHideParticles(true);p.SetTransparentBackground(true);"
			"setupLights(p,curSc.slot);p.SetReadyForDisplay(true);"
			"if(typeof p.TransitionToCamera==='function')p.TransitionToCamera('cam_'+curSc.cam,0);"
			"}catch(e){}}"
			"try{$.Schedule(0.15,settle);$.Schedule(0.40,settle);}catch(e){}"
			"}catch(e){}})();",
			static_cast<int>( def_index ), std::max( 0, paint_kit_id ),
			static_cast<unsigned long long>( req_seq ),
			static_cast<int>( def_index ),
			yaw, pitch,
			static_cast<int>( def_index ),
			tex_name.c_str( ),
			static_cast<unsigned long long>( req_seq ), static_cast<int>( def_index ),
			yaw, pitch, pitch, yaw );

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
			g_last_context_in_game = -1;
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
			velocity::debug::log( "[panorama_preview] wrap_external_image %s img=0x%llx src_fmt=%d view_fmt=%d %dx%d",
				g_wrapped_tex ? "OK" : "FAILED",
				static_cast<unsigned long long>( reinterpret_cast<std::uintptr_t>( snap.image ) ),
				static_cast<int>( snap.format ),
				g_wrapped_tex ? static_cast<int>( g_wrapped_tex->view_format ) : 0,
				snap.width, snap.height );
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
