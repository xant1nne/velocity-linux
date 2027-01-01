#include <core/features/changer/lobby.hpp>
#include <core/features/changer/panorama_preview.hpp>
#include <core/systems/lua/lua_engine.hpp>
#include <core/features/misc/scoreboard_weapons.hpp>
#include <core/features/esp/glow.hpp>
#include <core/features/misc/dlight.hpp>
#include <core/features/misc/other.hpp>
#include <core/features/esp/player/player.chams.hpp>
#include <core/features/world/world.hpp>
#include <core/features/world/scene.hpp>
#include <core/hooks/hooks.hpp>
#include <core/features/esp/visuals.hpp>
#include <core/features/esp/other/other.overlay.hpp>
#include <core/systems/model_preview.hpp>

#include <external/xdraw/xdraw.hpp>
#include <external/xdraw/blur.hpp>
#include <external/xdraw/post_process.hpp>
#include <core/rendering/render_pass.hpp>
#include <external/xdraw/xui/xui.hpp>
#include <core/rendering/context.hpp>
#include <core/rendering/presentation.hpp>
#include <core/rendering/capture.hpp>
#include <core/hooks/input_queue.hpp>
#include <core/systems/interfaces.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/particles.hpp>
#include <core/features/misc/hud.hpp>
#include <core/features/misc/fps_boost.hpp>
#include <core/features/movement/movement_feedback.hpp>
#include <core/features/misc/impacts.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <core/systems/render_discovery.hpp>
#include <SDL3/SDL_vulkan.h>
#include <pthread.h>
#include <thread>
#include <chrono>
#include <unistd.h>
#include <sys/syscall.h>
#include <utilities/hooking/dispatch.hpp>
#include <core/features/misc/removals.hpp>
#include <core/features/misc/flash_effect.hpp>
#include <core/systems/commands.hpp>
#include <core/features/misc/viewmodel.hpp>
#include <core/features/misc/camera.hpp>
#include <core/systems/visibility.hpp>
#include <external/imgui/imgui.h>
#include <external/imgui/backends/imgui_impl_vulkan.h>
#include <dlfcn.h>
#include <map>
#include <utilities/hooking/callback_guard.hpp>
#include <utilities/debug_log.hpp>
#include <stdexcept>
#include <cstdlib>
#include <string_view>
#define EXPORT extern "C" __attribute__( ( visibility( "default" ) ) )
namespace {
	std::atomic<PFN_vkQueuePresentKHR> cached_present{ };
	struct Instance {
		VkInstance handle;
		PFN_vkGetInstanceProcAddr next;
	};
	struct Device {
		VkInstance instance;
		VkPhysicalDevice physical;
		PFN_vkGetDeviceProcAddr next;
	};
	struct Queue {
		VkDevice device;
		uint32_t family;
	};
	struct Swapchain {
		VkDevice device;
		VkFormat format;
		VkExtent2D size;
		uint32_t count;
		bool drawable;
		bool blur;
		bool gamma_composite{ }, transfer_dst{ };
		std::vector<VkImage> images;
	};
	std::map<void*, Instance> instances;
	std::map<VkDevice, Device> devices;
	std::map<VkQueue, Queue> queues;
	std::map<VkSwapchainKHR, Swapchain> swapchains;
	struct frame_region {
		VkExtent2D size{ };
		VkRect2D content{ };
	};
	struct swapchain_image {
		VkSwapchainKHR swapchain{ };
		frame_region frame;
	};
	std::map<VkImage, swapchain_image> swapchain_images;

	void observe_frame( VkImage image, VkExtent2D source, VkOffset2D offset, VkExtent2D extent )
	{
		velocity::callback_guard lock;
		const auto found = swapchain_images.find( image );
		if ( found == swapchain_images.end( ) || !source.width || !source.height || !extent.width || !extent.height ||
			 offset.x < 0 || offset.y < 0 )
		{
			return;
		}
		const auto chain = swapchains.find( found->second.swapchain );
		if ( chain == swapchains.end( ) || std::uint32_t( offset.x ) > chain->second.size.width ||
			 std::uint32_t( offset.y ) > chain->second.size.height || extent.width > chain->second.size.width - offset.x ||
			 extent.height > chain->second.size.height - offset.y )
		{
			return;
		}

		found->second.frame = { source, { offset, extent } };
	}
	void* key( const void* handle )
	{
		return handle ? *reinterpret_cast<void* const*>( handle ) : nullptr;
	}
	bool visible = false;
	std::atomic<bool> capture_input{ }, text_input_focus{ }, input_sync_requested{ };
	// Accessed only by SDL's main thread; GUI capture never replaces game intent.
	std::map<SDL_WindowID, bool> requested_relative_modes;
	struct input_capture_session {
		SDL_WindowID window{};
		bool relative_before{}, cursor_before{}, text_before{}, owned_text{};
	} input_capture;
	std::atomic<int> menu_toggle_key{ SDL_SCANCODE_INSERT };
	std::atomic<SDL_Window*> input_window{ };
	velocity::input_queue pending_input;
	void drain_game_input( );
	void update_game( );
	bool menu_toggle_event( const SDL_Event& );
	bool queue_game_event( const SDL_Event& );
	bool filter_game_event( const SDL_Event& );
	bool watch_game_event( void*, SDL_Event* );
	SDL_Window* window = nullptr;
	hooking::dispatch poll_dispatch, peep_dispatch, relative_dispatch;
	thread_local int poll_depth = 0;
	using RelativeFn = bool ( * )( SDL_Window*, bool );
	RelativeFn real_relative( )
	{
		if ( auto original = relative_dispatch.original( ) )
		{
			return reinterpret_cast<RelativeFn>( original );
		}
		static auto fn = reinterpret_cast<RelativeFn>( dlsym( RTLD_NEXT, "SDL_SetWindowRelativeMouseMode" ) );
		return fn;
	}
	void ensure_game_input( )
	{
		static auto next_check = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < next_check )
		{
			return;
		}
		next_check = now + std::chrono::seconds( 1 );
		if ( poll_dispatch.active( ) && peep_dispatch.active( ) && relative_dispatch.active( ) )
		{
			return;
		}
		if ( !memory::find_module( "libclient.so" ) || !( SDL_WasInit( SDL_INIT_VIDEO ) & SDL_INIT_VIDEO ) )
		{
			return;
		}
		const auto sdl = memory::find_module( "libSDL3.so.0" );
		if ( !sdl ) return;
		const auto resolve_slot = [&]( const char* name, std::size_t prefix ) -> std::uintptr_t {
			const auto fn = memory::get_module_export_with_base( sdl->base, name );
			if ( !fn || !std::any_of( sdl->segments.begin(), sdl->segments.end(), [&](const auto& seg){return seg.executable && fn>=seg.begin && fn<=seg.end && prefix+6<=seg.end-fn;} ) ) return 0;
			std::array<unsigned char,10> code{};
			if (!memory::copy_read(fn,code.data(),prefix+6)) return 0;
			if (prefix && !(code[0]==0x40 && code[1]==0x0f && code[2]==0xb6 && code[3]==0xf6)) return 0;
			if (code[prefix]!=0xff || code[prefix+1]!=0x25) return 0;
			std::int32_t displacement{}; std::memcpy(&displacement,code.data()+prefix+2,4);
			const auto slot=fn+prefix+6+displacement;
			if (slot<sdl->base || !std::any_of(sdl->segments.begin(),sdl->segments.end(),[&](const auto& seg){return seg.writable && slot>=seg.begin && slot<=seg.end && seg.end-slot>=8;})) return 0;
			return slot-sdl->base;
		};
		if (!poll_dispatch.active()) {
			const auto slot=resolve_slot("SDL_PollEvent",0);
			if (slot && poll_dispatch.install(*sdl,slot,reinterpret_cast<std::uintptr_t>(&::SDL_PollEvent))) std::fprintf(stderr,"[velocity] native SDL PollEvent dispatch attached\n");
		}
		if (!peep_dispatch.active()) {
			const auto slot=resolve_slot("SDL_PeepEvents",0);
			if (slot && peep_dispatch.install(*sdl,slot,reinterpret_cast<std::uintptr_t>(&::SDL_PeepEvents))) std::fprintf(stderr,"[velocity] native SDL PeepEvents dispatch attached\n");
		}
		static bool watched = false;
		if ( !watched )
		{
			watched = SDL_AddEventWatch( watch_game_event, nullptr );
			if ( watched )
			{
				std::fprintf( stderr, "[velocity] native SDL event watch attached\n" );
			}
		}
		if (!relative_dispatch.active()) {
			const auto slot=resolve_slot("SDL_SetWindowRelativeMouseMode",4);
			if (slot && relative_dispatch.install(*sdl,slot,reinterpret_cast<std::uintptr_t>(&::SDL_SetWindowRelativeMouseMode))) std::fprintf(stderr,"[velocity] native SDL relative-mouse dispatch attached\n");
		}
	}
	void set_visible( bool value, bool publish_input = true )
	{
		if ( publish_input ) capture_input.store( value, std::memory_order_release );
		input_sync_requested.store( true, std::memory_order_release );
		if ( !value ) text_input_focus.store( false, std::memory_order_release );
		if ( value == visible )
		{
			return;
		}
		visible = value;
		std::fprintf( stderr, "[velocity] menu %s (input handoff queued)\n", visible ? "opened" : "closed" );
		velocity::set_menu_open( value );
		xui::ctx( ).input = { };
	}
	void synchronize_game_input( )
	{
		if ( !SDL_IsMainThread() || !input_sync_requested.exchange(false, std::memory_order_acq_rel) ) return;
		const bool capture = capture_input.load(std::memory_order_acquire);
		auto* target = input_capture.window ? SDL_GetWindowFromID(input_capture.window) : nullptr;
		if ( input_capture.window && !target ) {
			requested_relative_modes.erase(input_capture.window);
			input_capture = {};
			input_window.store(nullptr,std::memory_order_release);
		}
		bool opening = false;
		if ( capture && !input_capture.window ) {
			target = SDL_GetKeyboardFocus();
			if (!target) { input_sync_requested.store(true,std::memory_order_release); return; }
			const auto id = SDL_GetWindowID(target);
			if (!id) return;
			input_capture = {id,SDL_GetWindowRelativeMouseMode(target),SDL_CursorVisible(),SDL_TextInputActive(target),false};
			input_window.store(target,std::memory_order_release);
			opening = true;
		}
		if (!target || !input_capture.window) return;
		const auto request = requested_relative_modes.find(input_capture.window);
		const bool wanted = capture ? false : (request != requested_relative_modes.end() ? request->second : input_capture.relative_before);
		const bool current_rel = SDL_GetWindowRelativeMouseMode(target);
		const bool current_grab = SDL_GetWindowMouseGrab(target);
		const bool changed = current_rel != wanted;
		if (!capture) SDL_GetRelativeMouseState(nullptr,nullptr);
		if (capture && current_grab) {
			(void)SDL_SetWindowMouseGrab(target, false);
		}
		if (changed) {
			const auto fn = real_relative();
			if (!fn) {
				input_sync_requested.store(true,std::memory_order_release);
				return;
			}
			if (!fn(target,wanted)) {
				input_sync_requested.store(true,std::memory_order_release);
				static auto next_report = std::chrono::steady_clock::time_point{};
				const auto now = std::chrono::steady_clock::now();
				if (now >= next_report) {
					next_report = now + std::chrono::seconds(1);
					std::fprintf(stderr,"[velocity] menu mouse handoff failed: %s\n",SDL_GetError());
					velocity::debug::log("[sdl] menu_handoff_failed capture=%d wanted=%d err=%s",int(capture),int(wanted),SDL_GetError());
				}
				return;
			}
		}
		if (!capture && wanted && !SDL_GetWindowMouseGrab(target)) {
			(void)SDL_SetWindowMouseGrab(target, true);
		}
		if (capture) {
			SDL_ShowCursor();
			const bool text = text_input_focus.load(std::memory_order_acquire);
			if (text && !SDL_TextInputActive(target)) {
				input_capture.owned_text = SDL_StartTextInput(target);
				if (!input_capture.owned_text) input_sync_requested.store(true,std::memory_order_release);
			}
			else if (!text && input_capture.owned_text && !input_capture.text_before) {
				SDL_StopTextInput(target); input_capture.owned_text = false;
			}
		}
		else {
			SDL_GetRelativeMouseState(nullptr,nullptr);
			// SDL_SetWindowRelativeMouseMode(true) already manages cursor hiding;
			// only toggle cursor visibility manually when staying in non-relative mode.
			if (!wanted && !input_capture.cursor_before) SDL_HideCursor();
			if (input_capture.owned_text && !input_capture.text_before) SDL_StopTextInput(target);
		}
		if (opening || changed || !capture) {
			std::fprintf(stderr,"[velocity] menu mouse %s window=%u relative=%d\n",capture?"captured":"released",input_capture.window,int(wanted));
			velocity::debug::log("[sdl] menu_%s window=%u wanted=%d actual=%d driver=%s",
				capture?"captured":"released", input_capture.window, int(wanted),
				int(SDL_GetWindowRelativeMouseMode(target)),
				SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown");
		}
		if (!capture) { input_capture = {}; input_window.store(nullptr,std::memory_order_release); }
	}

	void transition_composite( VkCommandBuffer command, VkImage image, VkImageLayout before, VkImageLayout after )
	{
		VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
		barrier.srcAccessMask =
			before == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		barrier.oldLayout = before;
		barrier.newLayout = after;
		barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = image;
		barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		const VkPipelineStageFlags stage =
			VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
			VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		vkCmdPipelineBarrier( command, stage, stage, 0, 0,
							  nullptr, 0, nullptr, 1, &barrier );
	}
	void copy_composite( VkCommandBuffer command, VkImage source, VkImage target, VkExtent2D size,
						 VkImageLayout source_layout, VkImageLayout target_layout, VkImageLayout source_after,
						 VkImageLayout target_after )
	{
		transition_composite( command, source, source_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL );
		transition_composite( command, target, target_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL );
		VkImageCopy copy{ };
		copy.srcSubresource = copy.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		copy.extent = { size.width, size.height, 1 };
		vkCmdCopyImage( command, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );
		transition_composite( command, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, source_after );
		transition_composite( command, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, target_after );
	}
	void blit_composite( VkCommandBuffer command, VkImage source, VkImage target, VkRect2D source_region, VkRect2D target_region, VkImageLayout source_layout, VkImageLayout target_layout, VkImageLayout source_after, VkImageLayout target_after )
	{
		transition_composite( command, source, source_layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL );
		transition_composite( command, target, target_layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL );
		VkImageBlit region{ };
		region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		region.srcOffsets[ 0 ] = { source_region.offset.x, source_region.offset.y, 0 };
		region.srcOffsets[ 1 ] = { source_region.offset.x + int( source_region.extent.width ), source_region.offset.y + int( source_region.extent.height ), 1 };
		region.dstOffsets[ 0 ] = { target_region.offset.x, target_region.offset.y, 0 };
		region.dstOffsets[ 1 ] = { target_region.offset.x + int( target_region.extent.width ), target_region.offset.y + int( target_region.extent.height ), 1 };
		vkCmdBlitImage( command, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR );
		transition_composite( command, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, source_after );
		transition_composite( command, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, target_after );
	}
	struct Frame {
		VkImage image{ };
		VkImageView view{ };
		VkFramebuffer framebuffer{ };
		VkCommandPool pool{ };
		VkCommandBuffer command{ };
		VkSemaphore complete{ };
		VkFence fence{ };
		std::shared_ptr<xdraw::texture> composite;
	};
	struct Overlay {
		VkDevice device{ };
		VkSwapchainKHR swapchain{ };
		VkQueue queue{ };
		VkExtent2D size{ };
		bool scaled{ };
		VkRenderPass pass{ };
		ImGuiContext* context{ };
		std::vector<Frame> frames;
		std::vector<VkFence> ring_fences;
		std::uint64_t frame_seq{ 0 };
		bool attached = false, submitted = false;
	} overlay;
	void check( VkResult r )
	{
		if ( r != VK_SUCCESS )
		{
			throw std::runtime_error( "overlay Vulkan result " + std::to_string( r ) );
		}
	}
	void cleanup_overlay( )
	{
		if ( !overlay.device )
		{
			return;
		}
		auto& o = overlay;
		vkDeviceWaitIdle( o.device );
		auto* previous = ImGui::GetCurrentContext( );
		ImGui::SetCurrentContext( o.context );
		for ( auto& f : o.frames )
		{
			if ( f.framebuffer )
			{
				vkDestroyFramebuffer( o.device, f.framebuffer, nullptr );
			}
			f.framebuffer = { };
			f.composite.reset( );
		}
		velocity::shutdown_menu( );
		velocity::game::reset_game_hud( );
		velocity::game::clear_other_visuals( );
		features::misc::g_impacts.reset_render_resources( );
		features::changer::g_panorama_preview.reset_render_resources( );
		velocity::lua::g_engine.reset_render_resources( );
		xdraw::shutdown_post_process( );
		xdraw::shutdown_blur( );
		xdraw::shutdown( );
		if ( o.attached )
		{
			xdraw::detach_renderer( );
		}
		if ( o.context && ImGui::GetIO( ).BackendRendererUserData )
		{
			ImGui_ImplVulkan_Shutdown( );
		}
		if ( o.context )
		{
			ImGui::DestroyContext( o.context );
		}
		ImGui::SetCurrentContext( previous == o.context ? nullptr : previous );
		for ( auto& f : o.frames )
		{
			if ( f.fence )
			{
				vkDestroyFence( o.device, f.fence, nullptr );
			}
			if ( f.complete )
			{
				vkDestroySemaphore( o.device, f.complete, nullptr );
			}
			if ( f.pool )
			{
				vkDestroyCommandPool( o.device, f.pool, nullptr );
			}
			if ( f.framebuffer )
			{
				vkDestroyFramebuffer( o.device, f.framebuffer, nullptr );
			}
			if ( f.view )
			{
				vkDestroyImageView( o.device, f.view, nullptr );
			}
		}
		if ( o.pass )
		{
			vkDestroyRenderPass( o.device, o.pass, nullptr );
		}
		o = { };
	}
	void setup_overlay( VkQueue queue, VkSwapchainKHR handle, const Swapchain& s, VkExtent2D size, bool scaled )
	{
		auto& d = devices.at( s.device );
		const auto& q = queues.at( queue );
		auto next_i = instances.at( key( d.instance ) ).next;
		auto get_queues = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
			next_i( d.instance, "vkGetPhysicalDeviceQueueFamilyProperties" ) );
		uint32_t n = 0;
		get_queues( d.physical, &n, nullptr );
		std::vector<VkQueueFamilyProperties> props( n );
		get_queues( d.physical, &n, props.data( ) );
		if ( q.family >= n || !( props[ q.family ].queueFlags & VK_QUEUE_GRAPHICS_BIT ) || s.count < 2 )
		{
			throw std::runtime_error( "overlay needs a graphics present queue and >=2 swapchain images" );
		}
		auto& o = overlay;
		o.device = s.device;
		o.swapchain = handle;
		o.queue = queue;
		o.size = size;
		o.scaled = scaled;
		const bool gamma_composite = s.gamma_composite && !scaled;
		check( vkDeviceWaitIdle( s.device ) );
		const bool srgb = s.format == VK_FORMAT_B8G8R8A8_SRGB || s.format == VK_FORMAT_R8G8B8A8_SRGB;
		const VkFormat render_format =
			gamma_composite
				? ( s.format == VK_FORMAT_B8G8R8A8_SRGB ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R8G8B8A8_UNORM )
				: s.format;
		VkAttachmentDescription color{ };
		color.format = render_format;
		color.samples = VK_SAMPLE_COUNT_1_BIT;
		color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		color.initialLayout = color.finalLayout =
			( gamma_composite || scaled ) ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
		VkAttachmentReference reference{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
		VkSubpassDescription subpass{ };
		subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		subpass.colorAttachmentCount = 1;
		subpass.pColorAttachments = &reference;
		const auto dependencies = xdraw::gui_render_dependencies( );
		VkRenderPassCreateInfo pi{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
		pi.attachmentCount = 1;
		pi.pAttachments = &color;
		pi.subpassCount = 1;
		pi.pSubpasses = &subpass;
		pi.dependencyCount = dependencies.size( );
		pi.pDependencies = dependencies.data( );
		check( vkCreateRenderPass( s.device, &pi, nullptr, &o.pass ) );
		uint32_t count = 0;
		check( vkGetSwapchainImagesKHR( s.device, handle, &count, nullptr ) );
		std::vector<VkImage> images( count );
		check( vkGetSwapchainImagesKHR( s.device, handle, &count, images.data( ) ) );
		o.frames.resize( count );
		for ( uint32_t i = 0; i < count; i++ )
		{
			auto& f = o.frames[ i ];
			f.image = images[ i ];
			VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			vi.image = images[ i ];
			vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
			vi.format = s.format;
			vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			check( vkCreateImageView( s.device, &vi, nullptr, &f.view ) );
			VkCommandPoolCreateInfo pc{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
			pc.queueFamilyIndex = q.family;
			pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
			check( vkCreateCommandPool( s.device, &pc, nullptr, &f.pool ) );
			VkCommandBufferAllocateInfo ca{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
			ca.commandPool = f.pool;
			ca.commandBufferCount = 1;
			ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
			check( vkAllocateCommandBuffers( s.device, &ca, &f.command ) );
			VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
			check( vkCreateSemaphore( s.device, &si, nullptr, &f.complete ) );
			VkFenceCreateInfo fc{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
			fc.flags = VK_FENCE_CREATE_SIGNALED_BIT;
			check( vkCreateFence( s.device, &fc, nullptr, &f.fence ) );
		}
		o.ring_fences.assign( count, VK_NULL_HANDLE );
		o.frame_seq = 0;
		o.context = ImGui::CreateContext( );
		ImGui::GetIO( ).IniFilename = nullptr;
		ImGui::GetIO( ).LogFilename = nullptr;
		ImGui_ImplVulkan_InitInfo info{ };
		info.ApiVersion = VK_API_VERSION_1_0;
		info.Instance = d.instance;
		info.PhysicalDevice = d.physical;
		info.Device = s.device;
		info.Queue = queue;
		info.QueueFamily = q.family;
		info.VelocitySRGBTarget = srgb && !gamma_composite;
		info.RenderPass = o.pass;
		info.MinImageCount = 2;
		info.ImageCount = count;
		info.DescriptorPoolSize = 1024;
		if ( !ImGui_ImplVulkan_LoadFunctions(
				 info.ApiVersion,
				 []( const char* name, void* user ) -> PFN_vkVoidFunction {
					 const auto& d = *static_cast<Device*>( user );
					 auto next_i = instances.at( key( d.instance ) ).next;
					 if ( std::strncmp( name, "vkGetPhysicalDevice", 19 ) == 0 )
					 {
						 return next_i( d.instance, name );
					 }
					 if ( auto fn = d.next( overlay.device, name ) )
					 {
						 return fn;
					 }
					 return next_i( d.instance, name );
				 },
				 &d ) )
		{
			throw std::runtime_error( "Vulkan function loading failed" );
		}
		if ( !ImGui_ImplVulkan_Init( &info ) )
		{
			throw std::runtime_error( "ImGui Vulkan initialization failed" );
		}
		xdraw::attach_renderer( d.physical, s.device, queue, q.family,
								reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(
									next_i( d.instance, "vkGetPhysicalDeviceMemoryProperties" ) ),
								info.VelocitySRGBTarget );
		o.attached = true;
		const bool use_composite = gamma_composite || scaled;
		if ( use_composite )
		{
			std::fprintf( stderr, "[velocity] offscreen GUI composition enabled (per-frame pipelined)\n" );
		}
		for ( auto& f : o.frames )
		{
			if ( use_composite )
			{
				f.composite =
					xdraw::create_render_texture( size.width, size.height,
												  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
													  VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
												  render_format );
			}
			const VkImageView view = f.composite ? f.composite->view : f.view;
			VkFramebufferCreateInfo fi{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
			fi.renderPass = o.pass;
			fi.attachmentCount = 1;
			fi.pAttachments = &view;
			fi.width = size.width;
			fi.height = size.height;
			fi.layers = 1;
			check( vkCreateFramebuffer( s.device, &fi, nullptr, &f.framebuffer ) );
		}
		if ( !xdraw::initialize( ) )
		{
			throw std::runtime_error( "xdraw initialization failed" );
		}
		if ( s.blur && ( props[ q.family ].queueFlags & VK_QUEUE_COMPUTE_BIT ) )
		{
			auto format_properties = reinterpret_cast<PFN_vkGetPhysicalDeviceFormatProperties>(
				next_i( d.instance, "vkGetPhysicalDeviceFormatProperties" ) );
			VkFormatProperties source{ }, target{ };
			format_properties( d.physical, s.format, &source );
			format_properties( d.physical, VK_FORMAT_R8G8B8A8_UNORM, &target );
			const auto required = VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
								  VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
								  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
			if ( ( source.optimalTilingFeatures &
				   ( VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT ) ) ==
					 ( VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT ) &&
				 ( target.optimalTilingFeatures & required ) == required )
			{
				try
				{
					xdraw::initialize_blur( s.device, size, render_format );
				}
				catch ( const std::exception& error )
				{
					std::fprintf( stderr, "[velocity] background blur unavailable: %s\n", error.what( ) );
				}
				if ( use_composite || s.transfer_dst )
				{
					try
					{
						xdraw::initialize_post_process( s.device, size, render_format );
					}
					catch ( const std::exception& error )
					{
						std::fprintf( stderr, "[velocity] GPU post-process unavailable: %s\n", error.what( ) );
					}
				}
			}
		}
		velocity::initialize_menu_visibility( visible );
		if ( xdraw::background_blur_texture( ) )
		{
			std::fprintf( stderr, "[velocity] Vulkan background blur enabled\n" );
		}
		if ( window )
		{
			xui::initialize( window );
		}
		fprintf( stderr, "[velocity] SDL window backend: %s\n",
				 SDL_GetCurrentVideoDriver( ) ? SDL_GetCurrentVideoDriver( ) : "unknown" );
		fprintf( stderr, "[velocity] Vulkan overlay initialized (%ux%u), Insert toggles GUI\n", size.width,
				 size.height );
	}
	VkResult create_swapchain( VkDevice device, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* a, VkSwapchainKHR* out, PFN_vkCreateSwapchainKHR next )
	{
		velocity::callback_guard lock;
		const auto found=devices.find(device);
		if (found==devices.end() || !ci || !out) {
			lock.unlock();
			return next(device,ci,a,out);
		}
		const auto d=found->second;
		const auto instance=instances.find(key(d.instance));
		if (instance==instances.end()) {
			lock.unlock();
			return next(device,ci,a,out);
		}
		const auto next_i=instance->second.next;
		lock.unlock();
		if (!next_i) return next(device,ci,a,out);
		auto info = *ci;
		VkSurfaceCapabilitiesKHR caps{ };
		auto get_caps = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR>(
			next_i( d.instance, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR" ) );
		bool drawable = get_caps && get_caps( d.physical, ci->surface, &caps ) == VK_SUCCESS &&
						( caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT );
		if ( drawable )
		{
			info.imageUsage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
		}
		bool blur = drawable && ( caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT );
		if ( blur )
		{
			info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		}
		const bool srgb = ci->imageFormat == VK_FORMAT_B8G8R8A8_SRGB || ci->imageFormat == VK_FORMAT_R8G8B8A8_SRGB;
		const bool gamma_composite = srgb && blur && ( caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT );
		const bool transfer_dst = blur && ( caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT );
		if ( transfer_dst )
		{
			info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		}
		const auto result = next( device, &info, a, out );
		if ( result == VK_SUCCESS && *out )
		{
			uint32_t count = 0;
			const auto images = vkGetSwapchainImagesKHR( device, *out, &count, nullptr );
			drawable = drawable && images == VK_SUCCESS && count >= 2 && ci->imageExtent.width && ci->imageExtent.height;
			Swapchain chain{ device, ci->imageFormat, ci->imageExtent, count, drawable, blur, gamma_composite };
			VkFormatProperties format{ };
			vkGetPhysicalDeviceFormatProperties( d.physical, ci->imageFormat, &format );
			const auto required = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
				VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
			chain.transfer_dst = transfer_dst && ( format.optimalTilingFeatures & required ) == required;
			if ( drawable )
			{
				std::vector<VkImage> handles( count );
				if ( vkGetSwapchainImagesKHR( device, *out, &count, handles.data( ) ) == VK_SUCCESS )
				{
					handles.resize( count );
					chain.images = std::move(handles);
				}
			}
			// Publish copied metadata only after driver/WSI calls have returned.
			velocity::callback_guard publish;
			if (devices.contains(device)) {
				for (const auto image:chain.images)
					swapchain_images[image]={*out,{ci->imageExtent,{{0,0},ci->imageExtent}}};
				swapchains[*out]=std::move(chain);
			}
		}
		return result;
	}
	VKAPI_ATTR VkResult VKAPI_CALL present( VkQueue queue, const VkPresentInfoKHR* ci )
	{
		velocity::callback_guard lock( true );
		if ( !lock.owns_lock( ) )
		{
			const auto next = cached_present.load( std::memory_order_acquire );
			lock.unlock();
			return next ? next( queue, ci ) : VK_ERROR_INITIALIZATION_FAILED;
		}
		if ( !ci || ci->swapchainCount != 1 || !ci->pSwapchains || !ci->pImageIndices )
		{
			const auto next = cached_present.load( std::memory_order_acquire );
			lock.unlock();
			return next ? next( queue, ci ) : VK_ERROR_INITIALIZATION_FAILED;
		}
		auto qi = queues.find( queue );
		if ( qi == queues.end( ) )
		{
			return VK_ERROR_INITIALIZATION_FAILED;
		}
		auto next = cached_present.load( std::memory_order_acquire );
		if ( !next )
		{
			next = reinterpret_cast<PFN_vkQueuePresentKHR>(
				devices.at( qi->second.device ).next( qi->second.device, "vkQueuePresentKHR" ) );
		}

		const auto it = ci->swapchainCount == 1 ? swapchains.find( ci->pSwapchains[ 0 ] ) : swapchains.end( );
		if ( it == swapchains.end( ) || !it->second.drawable )
		{
			lock.unlock();
			return next( queue, ci );
		}
		frame_region frame{ it->second.size, { { 0, 0 }, it->second.size } };
		if ( ci->pImageIndices[ 0 ] >= it->second.images.size( ) )
		{
			lock.unlock();
			return next( queue, ci );
		}
		const auto image = swapchain_images.find( it->second.images[ ci->pImageIndices[ 0 ] ] );
		if ( image != swapchain_images.end( ) )
		{
			frame = image->second.frame;
		}
		const bool scaled = frame.size.width != it->second.size.width || frame.size.height != it->second.size.height ||
			frame.content.offset.x || frame.content.offset.y || frame.content.extent.width != it->second.size.width ||
			frame.content.extent.height != it->second.size.height;
		if ( scaled && !it->second.transfer_dst )
		{
			lock.unlock();
			return next( queue, ci );
		}
		xdraw::set_viewport( frame.size.width, frame.size.height );
		xui::set_input_viewport( { float( frame.content.offset.x ), float( frame.content.offset.y ), float( frame.content.extent.width ), float( frame.content.extent.height ) },
			float( it->second.size.width ), float( it->second.size.height ) );
		drain_game_input( );
		update_game( );
		try
		{
			ensure_game_input( );
		}
		catch ( const std::exception& error )
		{
			std::fprintf( stderr, "[velocity] SDL dispatch attach failed: %s\n", error.what( ) );
		}
		static bool auto_open = true;
		if ( auto_open )
		{
			auto_open = false;
			int count = 0;
			auto windows = SDL_GetWindows( &count );
			if ( count > 0 )
			{
				window = windows[ 0 ];
			}
			SDL_free( windows );
			if ( window )
			{
				xui::initialize( window );
			}
			set_visible( true );
		}
		if ( !visible && !( overlay.device && velocity::menu_draw_active( ) ) &&
			 !velocity::game::hud_active( ) && !velocity::game::visuals_active( ) &&
			 !xdraw::post_process_active( ) )
		{
			lock.unlock();
			return next( queue, ci );
		}

		if ( !velocity::supported_presentation( *ci ) )
		{
			lock.unlock();
			return next( queue, ci );
		}
		auto* previous = ImGui::GetCurrentContext( );
		bool submitted = false;
		VkPresentInfoKHR forwarded = *ci;
		try
		{
			if ( overlay.swapchain != it->first || overlay.queue != queue || overlay.size.width != frame.size.width ||
				 overlay.size.height != frame.size.height || overlay.scaled != scaled )
			{
				if ( previous == overlay.context )
				{
					previous = nullptr;
				}
				cleanup_overlay( );
				setup_overlay( queue, it->first, it->second, frame.size, scaled );
			}
			auto& o = overlay;
			ImGui::SetCurrentContext( o.context );
			ImGui::GetIO( ).DisplaySize = ImVec2( frame.size.width, frame.size.height );
			ImGui::GetIO( ).DisplayFramebufferScale = ImVec2( 1.f, 1.f );
			auto& f = o.frames.at( ci->pImageIndices[ 0 ] );
			const std::size_t ring_slot = o.ring_fences.empty( ) ? 0 : ( o.frame_seq % o.ring_fences.size( ) );
			const VkFence ring_fence = !o.ring_fences.empty( ) ? o.ring_fences[ ring_slot ] : VK_NULL_HANDLE;
			if ( ring_fence && ring_fence != f.fence )
			{
				const std::array<VkFence, 2> fences{ f.fence, ring_fence };
				check( vkWaitForFences( o.device, 2, fences.data( ), VK_TRUE, UINT64_MAX ) );
			}
			else
			{
				check( vkWaitForFences( o.device, 1, &f.fence, VK_TRUE, UINT64_MAX ) );
			}
			// Pick up events received while waiting for this swapchain image's prior GPU work.
			drain_game_input( );
			check( vkResetCommandPool( o.device, f.pool, 0 ) );
			menu_toggle_key.store( settings::g_misc.menu_key.value, std::memory_order_release );
			features::misc::fps_boost::record_render_thread( );
			xdraw::begin_frame( );
			velocity::ensure_menu_graphics( );
			velocity::game::draw_game_hud( );
			velocity::game::draw_game_visuals( );
			velocity::lua::g_engine.on_render( );
			if ( velocity::menu_draw_active( ) )
			{
				velocity::draw_menu( );
			}
			else
			{
				features::changer::g_panorama_preview.close( );
			}
			const bool wants_text = visible && xui::ctx( ).active_text_input != xui::null_id;
			if (text_input_focus.exchange(wants_text,std::memory_order_acq_rel) != wants_text)
				input_sync_requested.store(true,std::memory_order_release);
			xdraw::end_frame( );
			VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
			begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
			check( vkBeginCommandBuffer( f.command, &begin ) );
			native_preview::g_preview.record( f.command );
			if ( f.composite )
			{
				if ( scaled )
				{
					blit_composite( f.command, f.image, f.composite->image, frame.content, { { 0, 0 }, frame.size },
						VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_GENERAL );
				}
				else
				{
				copy_composite( f.command, f.image, f.composite->image, it->second.size,
								VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_UNDEFINED,
								VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_GENERAL );
				}
			}
			if ( xdraw::post_process_ready( ) )
			{
				xdraw::record_post_process( f.command, f.composite ? f.composite->image : f.image, frame.size,
											f.composite ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR );
			}
			if ( const auto preview_img = features::changer::g_panorama_preview.active_image( ); preview_img != VK_NULL_HANDLE )
			{
				VkImageMemoryBarrier p_barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
				p_barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
				p_barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
				p_barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				p_barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
				p_barrier.srcQueueFamilyIndex = p_barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
				p_barrier.image = preview_img;
				p_barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
				vkCmdPipelineBarrier( f.command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
									  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &p_barrier );
			}
			VkRenderPassBeginInfo pass{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
			pass.renderPass = o.pass;
			pass.framebuffer = f.framebuffer;
			pass.renderArea.extent = frame.size;
			vkCmdBeginRenderPass( f.command, &pass, VK_SUBPASS_CONTENTS_INLINE );
			xdraw::render( f.command, &pass, f.composite ? f.composite->image : f.image,
						   f.composite ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR );
			vkCmdEndRenderPass( f.command );
			if ( f.composite )
			{
				if ( scaled )
				{
					blit_composite( f.command, f.composite->image, f.image, { { 0, 0 }, frame.size }, frame.content,
						VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR );
				}
				else
				{
				copy_composite( f.command, f.composite->image, f.image, it->second.size, VK_IMAGE_LAYOUT_GENERAL,
								VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_GENERAL,
								VK_IMAGE_LAYOUT_PRESENT_SRC_KHR );
				}
			}
			check( vkEndCommandBuffer( f.command ) );
			const VkPipelineStageFlags wait_stage =
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
				( xdraw::post_process_ready( ) ? ( VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT ) : 0 );
			std::array<VkPipelineStageFlags, 8> stages_inline{};
			std::vector<VkPipelineStageFlags> stages_heap;
			const VkPipelineStageFlags* stage_ptr = stages_inline.data( );
			if ( ci->waitSemaphoreCount <= stages_inline.size( ) )
			{
				for ( uint32_t i = 0; i < ci->waitSemaphoreCount; ++i ) stages_inline[ i ] = wait_stage;
			}
			else
			{
				stages_heap.assign( ci->waitSemaphoreCount, wait_stage );
				stage_ptr = stages_heap.data( );
			}
			VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
			si.waitSemaphoreCount = ci->waitSemaphoreCount;
			si.pWaitSemaphores = ci->pWaitSemaphores;
			si.pWaitDstStageMask = stage_ptr;
			si.commandBufferCount = 1;
			si.pCommandBuffers = &f.command;
			si.signalSemaphoreCount = 1;
			si.pSignalSemaphores = &f.complete;
			check( vkResetFences( o.device, 1, &f.fence ) );
			auto result = vkQueueSubmit( queue, 1, &si, f.fence );
			if ( result != VK_SUCCESS )
			{
				throw std::runtime_error( "overlay submit failed" );
			}
			if ( !o.ring_fences.empty( ) ) o.ring_fences[ ring_slot ] = f.fence;
			++o.frame_seq;
			submitted = true;
			forwarded.waitSemaphoreCount = 1;
			forwarded.pWaitSemaphores = &f.complete;
			static bool reported_submission = false;
			if ( !reported_submission )
			{
				std::size_t vertices = 0;
				for ( auto l : { xdraw::layer::bottom, xdraw::layer::middle, xdraw::layer::top } )
				{
					vertices += xdraw::get( l ).vertices.size( );
				}
				std::fprintf(
					stderr,
					"[velocity] internal GUI submitted to game swapchain: %zu vertices, queue family %u\n",
					vertices, qi->second.family );
				reported_submission = true;
			}

		}
		catch ( const std::exception& error )
		{
			fprintf( stderr, "[velocity] %s; overlay disabled\n", error.what( ) );
			set_visible( false );
			if ( !submitted )
			{
				if ( previous == overlay.context )
				{
					previous = nullptr;
				}
				cleanup_overlay( );
			}
		}
		ImGui::SetCurrentContext( previous );
		lock.unlock( );
		return next( queue, submitted ? &forwarded : ci );
	}
#include <core/hooks/impl/native_render.inl>
} // namespace
EXPORT bool SDL_SetWindowRelativeMouseMode( SDL_Window* w, bool enabled )
{
	auto fn = real_relative( );
	if ( !fn )
	{
		return false;
	}
	if (SDL_IsMainThread()) {
		const auto id = SDL_GetWindowID(w);
		if (id) {
			const auto previous = requested_relative_modes.find(id);
			if (previous == requested_relative_modes.end() || previous->second != enabled) {
				std::fprintf(stderr,"[velocity] game mouse request window=%u relative=%d gui_capture=%d\n",id,int(enabled),int(capture_input.load(std::memory_order_acquire)));
				velocity::debug::log("[sdl] game_rel_req window=%u rel=%d gui_capture=%d",id,int(enabled),int(capture_input.load(std::memory_order_acquire)));
			}
			requested_relative_modes[id] = enabled;
		}
		input_sync_requested.store(true,std::memory_order_release);
	}
	if ( capture_input.load( std::memory_order_acquire ) && w == input_window.load( std::memory_order_acquire ) )
	{
		return fn( w, false );
	}
	const bool ok = fn( w, enabled );
	if ( !ok )
	{
		std::fprintf( stderr, "[velocity] game mouse request failed: relative=%d err=%s\n", int( enabled ), SDL_GetError( ) );
		velocity::debug::log( "[sdl] game_rel_fail rel=%d err=%s", int( enabled ), SDL_GetError( ) );
	}
	return ok;
}
namespace {
	void update_game( )
	{
		try
		{
			velocity::game::poll_local_player( settings::g_misc.reveal_radar.value );
			velocity::game::update_visuals( );
			velocity::game::set_scoreboard_weapons_enabled(settings::g_misc.m_scoreboard_weapons.enabled.value);
		}
		catch ( const std::exception& error )
		{
			std::fprintf( stderr, "[velocity] game update failed: %s\n", error.what( ) );
		}
	}
	bool intercept_event( SDL_Event& event )
	{
		if ( event.type >= SDL_EVENT_KEY_DOWN && event.type <= SDL_EVENT_TEXT_INPUT )
		{
			window = SDL_GetWindowFromID( event.key.windowID );
		}
		else if ( event.type >= SDL_EVENT_MOUSE_MOTION && event.type <= SDL_EVENT_MOUSE_WHEEL )
		{
			window = SDL_GetWindowFromID( event.motion.windowID );
		}
		else if ( event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_WINDOW_FOCUS_LOST )
		{
			window = SDL_GetWindowFromID( event.window.windowID );
		}
		if ( window )
		{
			xui::initialize( window );
		}
		if ( event.type == SDL_EVENT_WINDOW_FOCUS_GAINED && visible && window )
		{
			input_sync_requested.store(true,std::memory_order_release);
		}
		if ( menu_toggle_event( event ) )
		{
			set_visible( !visible, false );
			return true;
		}
		if ( visible && window )
		{
			const bool handled = xui::process_event( event );
			const bool input = ( event.type >= SDL_EVENT_KEY_DOWN && event.type <= SDL_EVENT_TEXT_INPUT ) ||
							   ( event.type >= SDL_EVENT_MOUSE_MOTION && event.type <= SDL_EVENT_MOUSE_WHEEL );
			return handled && input;
		}

		if ( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
			 event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
			 event.type == SDL_EVENT_WINDOW_FOCUS_LOST )
		{
			xui::process_event( event );
		}
		return false;
	}
	bool menu_toggle_event( const SDL_Event& event )
	{
		if ( event.type != SDL_EVENT_KEY_DOWN || event.key.repeat )
		{
			return false;
		}
		const auto key = static_cast<int>( event.key.scancode );
		return key == menu_toggle_key.load( std::memory_order_acquire ) &&
			   ( key == SDL_SCANCODE_INSERT || ( !text_input_focus.load( std::memory_order_acquire ) &&
				 !xui::game_text_input_active.load( std::memory_order_relaxed ) ) );
	}
	bool queue_game_event( const SDL_Event& event )
	{
		const bool toggle = menu_toggle_event( event );
		const bool capture = capture_input.load( std::memory_order_acquire );
		const bool input = ( event.type >= SDL_EVENT_KEY_DOWN && event.type <= SDL_EVENT_TEXT_INPUT ) ||
						   ( event.type >= SDL_EVENT_MOUSE_MOTION && event.type <= SDL_EVENT_MOUSE_WHEEL );
		const bool binding =
			( event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
			  event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
			  event.type == SDL_EVENT_WINDOW_FOCUS_LOST || event.type == SDL_EVENT_WINDOW_FOCUS_GAINED );
		if ( !toggle && !capture && !binding )
		{
			return false;
		}
		if ( !pending_input.push( event ) )
		{
			return false;
		}
		if ( toggle )
		{
			capture_input.store( !capture, std::memory_order_release );
			input_sync_requested.store( true, std::memory_order_release );
		}
		return toggle || ( capture && input );
	}
	bool watch_game_event( void*, SDL_Event* event )
	{
		if ( event )
		{
			if ( event->type == SDL_EVENT_KEY_DOWN && !capture_input.load( std::memory_order_acquire ) )
			{
				auto* focused = SDL_GetKeyboardFocus( );
				xui::game_text_input_active.store( focused && SDL_TextInputActive( focused ), std::memory_order_relaxed );
			}
			queue_game_event( *event );
		}
		return true;
	}
	bool filter_game_event( const SDL_Event& event )
	{
		if (event.type == SDL_EVENT_WINDOW_DESTROYED && SDL_IsMainThread()) {
			requested_relative_modes.erase(event.window.windowID);
			input_sync_requested.store(true,std::memory_order_release);
		}
		if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED && SDL_IsMainThread() && !capture_input.load(std::memory_order_acquire)) {
			const auto id = event.window.windowID;
			const auto req = requested_relative_modes.find(id);
			if (req != requested_relative_modes.end() && req->second) {
				if (auto* w = SDL_GetWindowFromID(id)) {
					if (!SDL_GetWindowMouseGrab(w)) (void)SDL_SetWindowMouseGrab(w, true);
					if (!SDL_GetWindowRelativeMouseMode(w)) {
						if (auto fn = real_relative()) {
							const bool ok = fn(w, true);
							velocity::debug::log("[sdl] focus_rearm window=%u ok=%d grab=%d", id, int(ok), int(SDL_GetWindowMouseGrab(w)));
						}
					}
				}
			}
		}
		if (event.type == SDL_EVENT_MOUSE_MOTION && !capture_input.load(std::memory_order_acquire)) {
			static auto next_motion_log = std::chrono::steady_clock::time_point{};
			static auto next_warp_rearm = std::chrono::steady_clock::time_point{};
			static int motion_count = 0;
			static float sum_xrel = 0.f, sum_yrel = 0.f, sum_abs_x = 0.f, sum_abs_y = 0.f, max_abs_x = 0.f, max_abs_y = 0.f;
			++motion_count;
			sum_xrel += event.motion.xrel;
			sum_yrel += event.motion.yrel;
			sum_abs_x += std::abs(event.motion.xrel);
			sum_abs_y += std::abs(event.motion.yrel);
			max_abs_x = std::max(max_abs_x, std::abs(event.motion.xrel));
			max_abs_y = std::max(max_abs_y, std::abs(event.motion.yrel));
			const auto now = std::chrono::steady_clock::now();
			if (now >= next_motion_log) {
				next_motion_log = now + std::chrono::seconds(2);
				auto* w = SDL_GetWindowFromID(event.motion.windowID);
				const int rel_m = w ? int(SDL_GetWindowRelativeMouseMode(w)) : -1;
				const int grab_m = w ? int(SDL_GetWindowMouseGrab(w)) : -1;
				const int foc_m = (w && SDL_GetKeyboardFocus() == w) ? 1 : 0;
				const char* drv = SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "unknown";
				velocity::debug::log("[sdl] motion n=%d sum=(%.1f,%.1f) abs=(%.1f,%.1f) max=(%.1f,%.1f) pos=(%.0f,%.0f) rel=%d grab=%d foc=%d driver=%s",
					motion_count, sum_xrel, sum_yrel, sum_abs_x, sum_abs_y, max_abs_x, max_abs_y,
					event.motion.x, event.motion.y, rel_m, grab_m, foc_m, drv);
				// Detect XWayland warp-cancel loop (large cumulative motion cancelling to ~0 net delta).
				if (w && rel_m == 1 && foc_m == 1 && SDL_IsMainThread() && now >= next_warp_rearm &&
					motion_count >= 40 && (sum_abs_x + sum_abs_y) >= 40.f &&
					std::abs(sum_xrel) <= 12.f && std::abs(sum_yrel) <= 12.f)
				{
					next_warp_rearm = now + std::chrono::seconds(3);
					if (auto fn = real_relative()) {
						(void)SDL_SetWindowMouseGrab(w, false);
						(void)fn(w, false);
						(void)SDL_SetWindowMouseGrab(w, true);
						const bool ok = fn(w, true);
						velocity::debug::log("[sdl] warp_loop_rearm ok=%d grab=%d rel=%d",
							int(ok), int(SDL_GetWindowMouseGrab(w)), int(SDL_GetWindowRelativeMouseMode(w)));
					}
				}
				motion_count = 0; sum_xrel = sum_yrel = sum_abs_x = sum_abs_y = max_abs_x = max_abs_y = 0.f;
			}
		}
		const bool toggle = menu_toggle_event( event );
		const bool input = ( event.type >= SDL_EVENT_KEY_DOWN && event.type <= SDL_EVENT_TEXT_INPUT ) ||
						   ( event.type >= SDL_EVENT_MOUSE_MOTION && event.type <= SDL_EVENT_MOUSE_WHEEL );
		if ( toggle )
		{
			return true;
		}
		if ( !capture_input.load( std::memory_order_acquire ) )
		{
			return false;
		}

		if ( event.type == SDL_EVENT_KEY_UP )
		{
			return false;
		}
		if ( event.type >= SDL_EVENT_KEY_DOWN && event.type <= SDL_EVENT_TEXT_INPUT )
		{
			return text_input_focus.load( std::memory_order_acquire );
		}
		return input;
	}
	void drain_game_input( )
	{
		SDL_Event event{ };
		std::array<char, 1024> text{ };
		unsigned limit = 0;
		while ( limit++ < 1024 && pending_input.pop( event, text ) )
		{
			intercept_event( event );
		}
		if ( !velocity::menu_draw_active( ) )
		{
			xui::binds::process( xui::ctx( ).input );
			xui::ctx( ).input.clear_frame( );

		}
	}
	struct poll_scope {
		poll_scope( )
		{
			++poll_depth;
		}
		~poll_scope( )
		{
			--poll_depth;
		}
	};
	void poll_main_thread_features( )
	{
		if (SDL_IsMainThread()) {
			static auto next_input_sync = std::chrono::steady_clock::time_point{};
			const auto now = std::chrono::steady_clock::now();
			if (now >= next_input_sync) {
				next_input_sync = now + std::chrono::milliseconds(16);
				synchronize_game_input();
			}
		}
		static const pid_t main_pid = getpid( );
		thread_local const pid_t self_tid = static_cast<pid_t>( syscall( SYS_gettid ) );
		if ( self_tid != main_pid ) return;
		static auto next_fast = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now( );
		if ( now < next_fast ) return;
		next_fast = now + std::chrono::milliseconds( 16 );
		velocity::game::update_scoreboard_weapons();
		features::changer::g_lobby.update( );
		features::movement::feedback::poll_main_thread( );
		static auto next = std::chrono::steady_clock::time_point{};
		if ( now < next ) return;
		next = now + std::chrono::milliseconds( 100 );
		features::misc::other::poll_native_clantag( );
		features::misc::fps_boost::poll_main_thread( );
	}
} // namespace
EXPORT bool SDL_PollEvent( SDL_Event* event )
{
	using Fn = bool ( * )( SDL_Event* );
	const auto original = poll_dispatch.original( );
	auto next = original ? reinterpret_cast<Fn>( original ) : []( ) {
		static auto fallback = reinterpret_cast<Fn>( dlsym( RTLD_NEXT, "SDL_PollEvent" ) );
		return fallback;
	}( );
	if ( !next )
	{
		return false;
	}
	poll_scope nested;
	// Clan selection is account-wide, so process it on the game's main thread
	// in the lobby too, before the server snapshots it on map connection.
	if ( poll_depth == 1 ) poll_main_thread_features( );
	if ( !event )
	{
		return next( nullptr );
	}
	while ( next( event ) )
	{
		if ( filter_game_event( *event ) )
		{
			continue;
		}
		return true;
	}
	return false;
}
EXPORT int SDL_PeepEvents( SDL_Event* events, int count, SDL_EventAction action, Uint32 minimum, Uint32 maximum )
{
	using Fn = int ( * )( SDL_Event*, int, SDL_EventAction, Uint32, Uint32 );
	const auto original = peep_dispatch.original( );
	auto next = original ? reinterpret_cast<Fn>( original ) : []( ) {
		static auto fallback = reinterpret_cast<Fn>( dlsym( RTLD_NEXT, "SDL_PeepEvents" ) );
		return fallback;
	}( );
	if ( !next )
	{
		return -1;
	}
	if ( !poll_depth && action == SDL_GETEVENT ) poll_main_thread_features( );
	if ( poll_depth || action != SDL_GETEVENT )
	{
		return next( events, count, action, minimum, maximum );
	}
	return velocity::read_filtered_events( events, count,
		[ & ]( SDL_Event* batch, int size ) { return next( batch, size, action, minimum, maximum ); },
		[]( const SDL_Event& event ) { return filter_game_event( event ); } );
}

namespace hooks {
	void initialize( )
	{
		if (const auto* disabled=std::getenv("VELOCITY_DISABLE_NATIVE_RENDER"); disabled && std::string_view(disabled)=="1") {
			velocity::debug::log("stage: native Vulkan hooks disabled by VELOCITY_DISABLE_NATIVE_RENDER");
			std::fprintf(stderr,"[velocity] native Vulkan hooks disabled by VELOCITY_DISABLE_NATIVE_RENDER\n");
			return;
		}
		pthread_t worker{ };
		if ( pthread_create( &worker, nullptr, native_bootstrap, nullptr ) == 0 )
		{
			pthread_detach( worker );
		}
	}
} // namespace hooks
