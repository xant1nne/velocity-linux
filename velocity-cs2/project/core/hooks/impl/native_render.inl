
velocity::game::native_render_layout native_layout;
std::uintptr_t native_base{ };
hooking::dispatch native_present_dispatch, native_create_dispatch, native_destroy_dispatch, native_device_dispatch,
	native_acquire_dispatch, native_create_device_dispatch, native_queue_dispatch;
PFN_vkCreateDevice native_real_create_device{ };
PFN_vkGetDeviceQueue native_real_queue{ };
PFN_vkQueuePresentKHR native_real_present{ };
PFN_vkCreateSwapchainKHR native_real_create{ };
PFN_vkDestroySwapchainKHR native_real_destroy{ };
PFN_vkDestroyDevice native_real_destroy_device{ };
PFN_vkAcquireNextImageKHR native_real_acquire{ };
std::atomic<bool> native_presented{ };
hooking::dispatch native_transfer_dispatches[ 4 ];
PFN_vkCmdBlitImage native_real_blit{ };
PFN_vkCmdCopyImage native_real_copy{ };
PFN_vkCmdBlitImage2 native_real_blit2{ };
PFN_vkCmdCopyImage2 native_real_copy2{ };

bool frame_subresources( const VkImageSubresourceLayers& source, const VkImageSubresourceLayers& target )
{
	return source.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT && target.aspectMask == VK_IMAGE_ASPECT_COLOR_BIT &&
		source.mipLevel == 0 && target.mipLevel == 0 && source.baseArrayLayer == 0 && target.baseArrayLayer == 0 &&
		source.layerCount == 1 && target.layerCount == 1;
}

template <class T> void observe_blit( VkImage image, const T& region )
{
	if ( !frame_subresources( region.srcSubresource, region.dstSubresource ) || region.srcOffsets[ 0 ].z != 0 ||
		 region.srcOffsets[ 1 ].z != 1 || region.dstOffsets[ 0 ].z != 0 || region.dstOffsets[ 1 ].z != 1 ||
		 region.srcOffsets[ 0 ].x < 0 || region.srcOffsets[ 0 ].y < 0 ||
		 region.srcOffsets[ 1 ].x <= region.srcOffsets[ 0 ].x || region.srcOffsets[ 1 ].y <= region.srcOffsets[ 0 ].y ||
		 region.dstOffsets[ 0 ].x < 0 || region.dstOffsets[ 0 ].y < 0 ||
		 region.dstOffsets[ 1 ].x <= region.dstOffsets[ 0 ].x || region.dstOffsets[ 1 ].y <= region.dstOffsets[ 0 ].y )
	{
		return;
	}

	observe_frame( image, { std::uint32_t( region.srcOffsets[ 1 ].x - region.srcOffsets[ 0 ].x ), std::uint32_t( region.srcOffsets[ 1 ].y - region.srcOffsets[ 0 ].y ) },
		{ region.dstOffsets[ 0 ].x, region.dstOffsets[ 0 ].y },
		{ std::uint32_t( region.dstOffsets[ 1 ].x - region.dstOffsets[ 0 ].x ), std::uint32_t( region.dstOffsets[ 1 ].y - region.dstOffsets[ 0 ].y ) } );
}

template <class T> void observe_copy( VkImage image, const T& region )
{
	if ( frame_subresources( region.srcSubresource, region.dstSubresource ) && region.srcOffset.z == 0 &&
		 region.dstOffset.z == 0 && region.extent.depth == 1 )
	{
		observe_frame( image, { region.extent.width, region.extent.height }, { region.dstOffset.x, region.dstOffset.y },
			{ region.extent.width, region.extent.height } );
	}
}

VKAPI_ATTR void VKAPI_CALL native_blit( VkCommandBuffer command, VkImage source, VkImageLayout source_layout, VkImage target, VkImageLayout target_layout, std::uint32_t count, const VkImageBlit* regions, VkFilter filter )
{
	if ( source != target && count == 1 && regions )
	{
		observe_blit( target, regions[ 0 ] );
	}
	native_real_blit( command, source, source_layout, target, target_layout, count, regions, filter );
}

VKAPI_ATTR void VKAPI_CALL native_copy( VkCommandBuffer command, VkImage source, VkImageLayout source_layout, VkImage target, VkImageLayout target_layout, std::uint32_t count, const VkImageCopy* regions )
{
	if ( source != target && count == 1 && regions )
	{
		observe_copy( target, regions[ 0 ] );
	}
	native_real_copy( command, source, source_layout, target, target_layout, count, regions );
}

VKAPI_ATTR void VKAPI_CALL native_blit2( VkCommandBuffer command, const VkBlitImageInfo2* info )
{
	if ( info && info->srcImage != info->dstImage && info->regionCount == 1 && info->pRegions )
	{
		observe_blit( info->dstImage, info->pRegions[ 0 ] );
	}
	native_real_blit2( command, info );
}

VKAPI_ATTR void VKAPI_CALL native_copy2( VkCommandBuffer command, const VkCopyImageInfo2* info )
{
	if ( info && info->srcImage != info->dstImage && info->regionCount == 1 && info->pRegions )
	{
		observe_copy( info->dstImage, info->pRegions[ 0 ] );
	}
	native_real_copy2( command, info );
}

template <class T> T native_read( std::uintptr_t address )
{
	return memory::safe_read<T>( address ).value_or( T{ } );
}
bool native_snapshot( )
{
	const auto rd = native_read<std::uintptr_t>( native_layout.device_root );
	const auto manager = native_read<std::uintptr_t>( native_layout.manager_root );
	if ( !rd || !manager || native_read<std::uintptr_t>( rd ) != native_layout.device_vtable ||
		 native_read<std::uintptr_t>( manager ) != native_layout.manager_vtable )
	{
		return false;
	}
	const auto instance = native_read<VkInstance>( manager + native_layout.instance_offset );
	const auto device = native_read<VkDevice>( rd + native_layout.device_offset );
	const auto physical = native_read<VkPhysicalDevice>( rd + native_layout.physical_offset );
	const auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>( SDL_Vulkan_GetVkGetInstanceProcAddr( ) );
	const auto gdpa = instance && gipa
						  ? reinterpret_cast<PFN_vkGetDeviceProcAddr>( gipa( instance, "vkGetDeviceProcAddr" ) )
						  : nullptr;
	if ( !instance || !device || !physical || !gipa || !gdpa )
	{
		return false;
	}

	const auto ik = native_read<void*>( reinterpret_cast<std::uintptr_t>( instance ) );
	const auto pk = native_read<void*>( reinterpret_cast<std::uintptr_t>( physical ) );
	if ( !ik || !pk || !native_read<void*>( reinterpret_cast<std::uintptr_t>( device ) ) )
	{
		return false;
	}
	std::array<std::pair<VkQueue,std::uint32_t>,2> captured{};
	bool queue_ready = false;
	for ( unsigned i = 0; i < 2; i++ )
	{
		const auto queue = native_read<VkQueue>( rd + native_layout.queue_offset + 8 * i );
		const auto family = native_read<std::uint32_t>( rd + native_layout.family_offset + 4 * i );
		if ( queue && family < 64 && native_read<void*>( reinterpret_cast<std::uintptr_t>( queue ) ) )
		{
			captured[i]={queue,family};
			queue_ready = true;
		}
	}
	// Resolve SDL/driver dispatches before taking the shared callback lock.
	velocity::callback_guard lock(true);
	if (!lock.owns_lock()) return false;
	instances[ ik ] = { instance, gipa };
	instances[ pk ] = { instance, gipa };
	devices[ device ] = { instance, physical, gdpa };
	for (const auto& [queue,family]:captured) if (queue) queues[queue]={device,family};
	return queue_ready;
}

VKAPI_ATTR VkResult VKAPI_CALL native_create_device( VkPhysicalDevice physical, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks* a, VkDevice* out )
{
	const auto result = native_real_create_device( physical, ci, a, out );
	if ( result == VK_SUCCESS && out && *out )
	{
		const auto manager = native_read<std::uintptr_t>( native_layout.manager_root );
		const auto instance = manager && native_read<std::uintptr_t>( manager ) == native_layout.manager_vtable
								  ? native_read<VkInstance>( manager + native_layout.instance_offset )
								  : VK_NULL_HANDLE;
		const auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>( SDL_Vulkan_GetVkGetInstanceProcAddr( ) );
		const auto gdpa = instance && gipa
							  ? reinterpret_cast<PFN_vkGetDeviceProcAddr>( gipa( instance, "vkGetDeviceProcAddr" ) )
							  : nullptr;
		if ( gdpa )
		{
			velocity::callback_guard lock;
			instances[ key( instance ) ] = { instance, gipa };
			instances[ key( physical ) ] = { instance, gipa };
			devices[ *out ] = { instance, physical, gdpa };
			std::fprintf( stderr, "[velocity] native Vulkan device captured from vkCreateDevice\n" );
		}
	}
	return result;
}
VKAPI_ATTR void VKAPI_CALL native_get_queue( VkDevice device, std::uint32_t family, std::uint32_t index, VkQueue* out )
{
	native_real_queue( device, family, index, out );
	if ( out && *out )
	{
		velocity::callback_guard lock;
		if ( !devices.contains( device ) )
		{
			lock.unlock();
			native_snapshot( );
			return;
		}
		if ( devices.contains( device ) )
		{
			queues[ *out ] = { device, family };
		}
	}
}
VKAPI_ATTR VkResult VKAPI_CALL native_present( VkQueue queue, const VkPresentInfoKHR* ci )
{
	velocity::callback_guard lock( true );
	if ( !lock.owns_lock( ) )
	{
		return native_real_present( queue, ci );
	}
	try
	{
		if ( !queues.contains( queue ) )
		{
			lock.unlock();
			native_snapshot( );
			return native_real_present( queue, ci );
		}

		if ( ci && ci->swapchainCount == 1 && !swapchains.contains( ci->pSwapchains[ 0 ] ) )
		{
			lock.unlock( );
			const auto result = native_real_present( queue, ci );
			if ( result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR )
			{
				native_presented.store( true, std::memory_order_release );
			}
			return result;
		}

		lock.unlock( );
		return present( queue, ci );
	}
	catch ( const std::exception& error )
	{
		std::fprintf( stderr, "[velocity] native present fallback: %s\n", error.what( ) );
		if ( lock.owns_lock( ) )
		{
			lock.unlock( );
		}
		return native_real_present( queue, ci );
	}
}
VKAPI_ATTR VkResult VKAPI_CALL native_create_swapchain( VkDevice d, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* a, VkSwapchainKHR* out )
{
	{
		velocity::callback_guard lock;
		if (!devices.contains(d)) {
			lock.unlock();
			native_snapshot();
		}
	}
	return create_swapchain( d, ci, a, out, native_real_create );
}
VKAPI_ATTR void VKAPI_CALL native_destroy_swapchain( VkDevice d, VkSwapchainKHR handle, const VkAllocationCallbacks* a )
{
	velocity::callback_guard lock;
	if ( overlay.swapchain == handle )
	{
		cleanup_overlay( );
	}
	std::erase_if( swapchain_images, [ & ]( const auto& item ) { return item.second.swapchain == handle; } );
	swapchains.erase( handle );
	lock.unlock();
	native_real_destroy( d, handle, a );
}
VKAPI_ATTR void VKAPI_CALL native_destroy_device( VkDevice d, const VkAllocationCallbacks* a )
{
	velocity::callback_guard lock;
	if ( overlay.device == d )
	{
		set_visible( false );
		cleanup_overlay( );
	}
	std::erase_if( queues, [ & ]( const auto& item ) { return item.second.device == d; } );
	std::erase_if( swapchain_images, [ & ]( const auto& item ) {
		const auto chain = swapchains.find( item.second.swapchain );
		return chain != swapchains.end( ) && chain->second.device == d;
	} );
	std::erase_if( swapchains, [ & ]( const auto& item ) { return item.second.device == d; } );
	devices.erase( d );
	lock.unlock();
	native_real_destroy_device( d, a );
}
VKAPI_ATTR VkResult VKAPI_CALL native_acquire( VkDevice d, VkSwapchainKHR handle, std::uint64_t timeout, VkSemaphore semaphore, VkFence fence, std::uint32_t* index )
{

	static bool requested = false;
	{
		velocity::callback_guard lock;
		if ( handle && !requested && native_presented.load( std::memory_order_acquire ) &&
			 !swapchains.contains( handle ) && devices.contains( d ) )
		{
			requested = true;
			std::fprintf( stderr,
						  "[velocity] requesting native swapchain recreation after initial presentation\n" );
			return VK_ERROR_OUT_OF_DATE_KHR;
		}
	}

	const auto result = native_real_acquire( d, handle, timeout, semaphore, fence, index );
	if ( ( result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR ) && index )
	{
		velocity::callback_guard lock;
		const auto chain = swapchains.find( handle );
		if ( chain != swapchains.end( ) && *index < chain->second.images.size( ) )
		{
			const auto image = swapchain_images.find( chain->second.images[ *index ] );
			if ( image != swapchain_images.end( ) )
			{
				image->second.frame = { chain->second.size, { { 0, 0 }, chain->second.size } };
			}
		}
	}

	return result;
}
void* native_bootstrap( void* )
{

	Dl_info self{ };
	if ( !dladdr( reinterpret_cast<void*>( &native_bootstrap ), &self ) || !self.dli_fname ||
		 !dlopen( self.dli_fname, RTLD_NOW | RTLD_NOLOAD ) )
	{
		return nullptr;
	}
	std::fprintf( stderr, "[velocity] injected; waiting for native Vulkan renderer\n" );
	try
	{
		for ( ;; )
		{
			// Early renderer hooks run inside the game's module initialization.
			// Leave that path untouched until module discovery reports the client.
			if (!memory::find_module("libclient.so")) {
				static bool reported=false;
				if (!reported) {
					reported=true;
					std::fprintf(stderr,"[velocity] native Vulkan hooks deferred until libclient.so is loaded\n");
					velocity::debug::log("stage: native Vulkan hooks deferred until libclient.so");
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
				continue;
			}
			const auto module = memory::find_module( "librendersystemvulkan.so" );
			if ( module )
			{

				static void* renderer_hold = nullptr;
				if ( !renderer_hold )
				{
					renderer_hold = dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
				}
				if ( !renderer_hold )
				{
					std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
					continue;
				}
				static bool discovered = false;
				if ( !discovered )
				{
					const auto layout = velocity::game::discover_native_renderer( *module );
					if ( !layout )
					{
						static bool reported = false;
						if ( !reported )
						{
							reported = true;
							std::fprintf( stderr, "[velocity] native Vulkan context not recognized; waiting "
												  "without installing hooks\n" );
						}
						std::this_thread::sleep_for( std::chrono::milliseconds( 900 ) );
						continue;
					}
					native_layout = *layout;
					discovered = true;
					std::fprintf( stderr, "[velocity] native Vulkan context discovered from named dispatches and "
										  "live RTTI; no renderer RVA catalog\n" );
				}
				// dispatch installation calls dlopen: never hold callback_guard
				// while entering the dynamic loader (loader/callback lock inversion).
				native_base = module->base;
				{
					const bool context_ready = native_snapshot( );
					native_real_create_device =
						native_read<PFN_vkCreateDevice>( native_layout.slots.at( "vkCreateDevice" ) );
					native_real_queue =
						native_read<PFN_vkGetDeviceQueue>( native_layout.slots.at( "vkGetDeviceQueue" ) );
					native_real_present =
						native_read<PFN_vkQueuePresentKHR>( native_layout.slots.at( "vkQueuePresentKHR" ) );
					native_real_create =
						native_read<PFN_vkCreateSwapchainKHR>( native_layout.slots.at( "vkCreateSwapchainKHR" ) );
					native_real_destroy =
						native_read<PFN_vkDestroySwapchainKHR>( native_layout.slots.at( "vkDestroySwapchainKHR" ) );
					native_real_destroy_device =
						native_read<PFN_vkDestroyDevice>( native_layout.slots.at( "vkDestroyDevice" ) );
					native_real_acquire =
						native_read<PFN_vkAcquireNextImageKHR>( native_layout.slots.at( "vkAcquireNextImageKHR" ) );

					if ( context_ready && native_real_present && native_real_create && native_real_destroy &&
						 native_real_destroy_device && native_real_acquire && native_real_create_device &&
						 native_real_queue )
					{

						const bool cd = native_create_device_dispatch.install_external(
							*module, native_layout.slots.at( "vkCreateDevice" ) - native_base,
							reinterpret_cast<std::uintptr_t>( native_real_create_device ),
							reinterpret_cast<std::uintptr_t>( &native_create_device ) );
						const bool q = cd && native_queue_dispatch.install_external(
												 *module, native_layout.slots.at( "vkGetDeviceQueue" ) - native_base,
												 reinterpret_cast<std::uintptr_t>( native_real_queue ),
												 reinterpret_cast<std::uintptr_t>( &native_get_queue ) );
						const bool acq =
							q && native_acquire_dispatch.install_external(
									 *module, native_layout.slots.at( "vkAcquireNextImageKHR" ) - native_base,
									 reinterpret_cast<std::uintptr_t>( native_real_acquire ),
									 reinterpret_cast<std::uintptr_t>( &native_acquire ) );
						const bool dev = acq && native_device_dispatch.install_external(
													*module, native_layout.slots.at( "vkDestroyDevice" ) - native_base,
													reinterpret_cast<std::uintptr_t>( native_real_destroy_device ),
													reinterpret_cast<std::uintptr_t>( &native_destroy_device ) );
						const bool c =
							dev && native_create_dispatch.install_external(
									   *module, native_layout.slots.at( "vkCreateSwapchainKHR" ) - native_base,
									   reinterpret_cast<std::uintptr_t>( native_real_create ),
									   reinterpret_cast<std::uintptr_t>( &native_create_swapchain ) );
						const bool d =
							c && native_destroy_dispatch.install_external(
									 *module, native_layout.slots.at( "vkDestroySwapchainKHR" ) - native_base,
									 reinterpret_cast<std::uintptr_t>( native_real_destroy ),
									 reinterpret_cast<std::uintptr_t>( &native_destroy_swapchain ) );
						native_real_blit = native_read<PFN_vkCmdBlitImage>( native_layout.slots.at( "vkCmdBlitImage" ) );
						native_real_copy = native_read<PFN_vkCmdCopyImage>( native_layout.slots.at( "vkCmdCopyImage" ) );
						const std::array names{ "vkCmdBlitImage", "vkCmdCopyImage", "vkCmdBlitImage2", "vkCmdCopyImage2" };
						const std::array replacements{ reinterpret_cast<std::uintptr_t>( &native_blit ), reinterpret_cast<std::uintptr_t>( &native_copy ),
							reinterpret_cast<std::uintptr_t>( &native_blit2 ), reinterpret_cast<std::uintptr_t>( &native_copy2 ) };
						bool transfers = d && native_real_blit && native_real_copy;
						for ( std::size_t i = 0; i < names.size( ) && transfers; ++i )
						{
							const auto slot = native_layout.slots.find( names[ i ] );
							if ( slot == native_layout.slots.end( ) )
							{
								continue;
							}
							const auto original = native_read<std::uintptr_t>( slot->second );
							if ( i == 2 ) native_real_blit2 = reinterpret_cast<PFN_vkCmdBlitImage2>( original );
							if ( i == 3 ) native_real_copy2 = reinterpret_cast<PFN_vkCmdCopyImage2>( original );
							if ( original )
							{
								transfers = native_transfer_dispatches[ i ].install_external( *module, slot->second - native_base, original, replacements[ i ] );
							}
						}
						const bool p = transfers && native_present_dispatch.install_external(
												*module, native_layout.slots.at( "vkQueuePresentKHR" ) - native_base,
												reinterpret_cast<std::uintptr_t>( native_real_present ),
												reinterpret_cast<std::uintptr_t>( &native_present ) );
						if ( p )
						{
							cached_present.store( native_real_present, std::memory_order_release );
							std::fprintf( stderr,
										  "[velocity] native Vulkan Present/CreateSwapchain/DestroySwapchain "
										  "hooks attached; no layer required\n" );
							return nullptr;
						}
						for ( auto& hook : native_transfer_dispatches )
						{
							( void )hook.reset( );
						}
						( void )native_destroy_dispatch.reset( );
						( void )native_create_dispatch.reset( );
						( void )native_device_dispatch.reset( );
						( void )native_acquire_dispatch.reset( );
						( void )native_queue_dispatch.reset( );
						( void )native_create_device_dispatch.reset( );
					}
				}
			}
			std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
		}
	}
	catch ( const std::exception& error )
	{
		std::fprintf( stderr, "[velocity] native bootstrap failed: %s\n", error.what( ) );
	}
	return nullptr;
}
