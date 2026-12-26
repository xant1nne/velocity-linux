#include <external/xdraw/vulkan_renderer.hpp>
#include <external/imgui/imgui.h>
#include <external/imgui/backends/imgui_impl_vulkan.h>
#include <cstring>
#include <stdexcept>
#include <algorithm>
#include <vector>
#include <bit>
namespace xdraw {
	namespace {
		PFN_vkGetPhysicalDeviceMemoryProperties get_memory_properties = vkGetPhysicalDeviceMemoryProperties;
		bool srgb_target{ };
		VkPhysicalDevice physical{ };
		VkDevice device{ };
		VkQueue queue{ };
		VkCommandPool pool{ };
		std::vector<std::weak_ptr<texture>> textures;
		void check( VkResult result )
		{
			if ( result != VK_SUCCESS )
			{
				throw std::runtime_error( "Vulkan resource operation failed: " + std::to_string( result ) );
			}
		}
		uint32_t memory_type( uint32_t bits, VkMemoryPropertyFlags flags )
		{
			VkPhysicalDeviceMemoryProperties p;
			get_memory_properties( physical, &p );
			for ( uint32_t i = 0; i < p.memoryTypeCount; i++ )
			{
				if ( ( bits & ( 1u << i ) ) && ( p.memoryTypes[ i ].propertyFlags & flags ) == flags )
				{
					return i;
				}
			}
			throw std::runtime_error( "No suitable Vulkan memory type" );
		}
	} // namespace
	void attach_renderer( VkPhysicalDevice p, VkDevice d, VkQueue q, uint32_t family,
						  PFN_vkGetPhysicalDeviceMemoryProperties query, bool srgb )
	{
		srgb_target = srgb;
		get_memory_properties = query ? query : vkGetPhysicalDeviceMemoryProperties;
		physical = p;
		device = d;
		queue = q;
		VkCommandPoolCreateInfo ci{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
		ci.queueFamilyIndex = family;
		ci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
		check( vkCreateCommandPool( device, &ci, nullptr, &pool ) );
	}
	renderer_context current_renderer( )
	{
		renderer_context c{ device, {} };
		get_memory_properties( physical, &c.memory );
		VkImageFormatProperties p{ };
		if ( vkGetPhysicalDeviceImageFormatProperties( physical, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TYPE_2D,
													   VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0,
													   &p ) == VK_SUCCESS )
		{
			c.color_samples = p.sampleCounts;
		}
		if ( vkGetPhysicalDeviceImageFormatProperties(
				 physical, VK_FORMAT_D32_SFLOAT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
				 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &p ) == VK_SUCCESS )
		{
			c.depth_samples = p.sampleCounts;
		}
		return c;
	}
	void wait_renderer_idle( )
	{
		if ( queue )
		{
			check( vkQueueWaitIdle( queue ) );
		}
	}
	void detach_renderer( )
	{
		// Persistent caches can outlive a swapchain and the ImGui backend. Release
		// their Vulkan handles while the backend and device are still alive.
		for ( auto& weak : textures ) if ( auto item = weak.lock( ) ) item->release( );
		textures.clear( );
		if ( pool )
		{
			vkDestroyCommandPool( device, pool, nullptr );
		}
		pool = { };
		device = { };
		queue = { };
		physical = { };
	}
	texture::~texture( )
	{
		release( );
	}
	void texture::release( )
	{
		if ( descriptor )
		{
			ImGui_ImplVulkan_RemoveTexture( descriptor );
		}
		if ( sampler )
		{
			vkDestroySampler( device, sampler, nullptr );
		}
		if ( view )
		{
			vkDestroyImageView( device, view, nullptr );
		}
		if ( image && owns_image )
		{
			vkDestroyImage( device, image, nullptr );
		}
		if ( memory )
		{
			vkFreeMemory( device, memory, nullptr );
		}
		descriptor = {}; sampler = {}; view = {}; image = {}; memory = {}; device = {}; view_format = VK_FORMAT_UNDEFINED; uploaded = false; owns_image = true;
	}
	std::shared_ptr<texture> create_render_texture( int width, int height, VkImageUsageFlags usage, VkFormat format,
													uint32_t mip_levels, VkFilter filter )
	{
		if ( width <= 0 || height <= 0 || width > 16384 || height > 16384 )
		{
			return { };
		}
		auto t = std::make_shared<texture>( );
		t->device = device;
		t->width = width;
		t->height = height;
		t->mip_levels = mip_levels;
		VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		ci.imageType = VK_IMAGE_TYPE_2D;
		ci.format = format;
		ci.extent = { uint32_t( width ), uint32_t( height ), 1 };
		ci.mipLevels = mip_levels;
		ci.arrayLayers = 1;
		ci.samples = VK_SAMPLE_COUNT_1_BIT;
		ci.tiling = VK_IMAGE_TILING_OPTIMAL;
		ci.usage = usage;
		check( vkCreateImage( device, &ci, nullptr, &t->image ) );
		VkMemoryRequirements req;
		vkGetImageMemoryRequirements( device, t->image, &req );
		VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		ai.allocationSize = req.size;
		ai.memoryTypeIndex = memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
		check( vkAllocateMemory( device, &ai, nullptr, &t->memory ) );
		check( vkBindImageMemory( device, t->image, t->memory, 0 ) );
		VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		vi.image = t->image;
		vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vi.format = ci.format;
		vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mip_levels, 0, 1 };
		check( vkCreateImageView( device, &vi, nullptr, &t->view ) );
		t->view_format = vi.format;
		VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
		si.magFilter = si.minFilter = filter;
		si.mipmapMode = filter == VK_FILTER_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
		si.maxLod = float( mip_levels - 1 );
		si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		check( vkCreateSampler( device, &si, nullptr, &t->sampler ) );
		t->descriptor = ImGui_ImplVulkan_AddTexture( t->sampler, t->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
		if ( !t->descriptor )
		{
			throw std::runtime_error( "Failed to allocate texture descriptor" );
		}
		std::erase_if( textures, []( const auto& weak ) { return weak.expired( ); } );
		textures.push_back( t );
		return t;
	}
	std::shared_ptr<texture> wrap_external_image( VkImage external_image, VkFormat format, int width, int height,
												  VkFilter filter, bool force_opaque_alpha )
	{
		if ( !device || !external_image || format == VK_FORMAT_UNDEFINED || width <= 0 || height <= 0 ||
			 width > 16384 || height > 16384 )
		{
			return { };
		}
		auto t = std::make_shared<texture>( );
		t->device = device;
		t->image = external_image;
		t->owns_image = false;
		t->width = width;
		t->height = height;
		t->mip_levels = 1;
		VkFormat view_format = format;
		if ( !srgb_target )
		{
			if ( format == VK_FORMAT_R8G8B8A8_SRGB )
			{
				view_format = VK_FORMAT_R8G8B8A8_UNORM;
			}
			else if ( format == VK_FORMAT_B8G8R8A8_SRGB )
			{
				view_format = VK_FORMAT_B8G8R8A8_UNORM;
			}
		}
		VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		vi.image = external_image;
		vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vi.format = view_format;
		if ( force_opaque_alpha )
		{
			vi.components = { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
							  VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_ONE };
		}
		vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		if ( vkCreateImageView( device, &vi, nullptr, &t->view ) != VK_SUCCESS )
		{
			if ( view_format == format )
			{
				return { };
			}
			vi.format = format;
			if ( vkCreateImageView( device, &vi, nullptr, &t->view ) != VK_SUCCESS )
			{
				return { };
			}
		}
		t->view_format = vi.format;
		VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
		si.magFilter = si.minFilter = filter;
		si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
		si.maxLod = 0.0f;
		si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		if ( vkCreateSampler( device, &si, nullptr, &t->sampler ) != VK_SUCCESS )
		{
			return { };
		}
		t->descriptor = ImGui_ImplVulkan_AddTexture( t->sampler, t->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
		if ( !t->descriptor )
		{
			return { };
		}
		t->uploaded = true;
		std::erase_if( textures, []( const auto& weak ) { return weak.expired( ); } );
		textures.push_back( t );
		return t;
	}
	std::shared_ptr<texture> create_srv_from_rgba( const std::uint8_t* pixels, int width, int height, bool mipmaps )
	{
		if ( !device || !physical || !queue || !pool || !pixels || width <= 0 || height <= 0 )
		{
			return { };
		}
		auto result =
			create_render_texture( width, height, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
								   srgb_target ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM,
								   mipmaps ? std::bit_width( unsigned( std::max( width, height ) ) ) : 1,
								   mipmaps ? VK_FILTER_LINEAR : VK_FILTER_NEAREST );
		if ( result )
		{
			update_texture( *result, pixels, width, height );
		}
		return result;
	}

	void update_texture( texture& t, const std::uint8_t* pixels, int width, int height )
	{
		if ( !pixels || width != t.width || height != t.height )
		{
			throw std::runtime_error( "Invalid texture update" );
		}

		if ( t.uploaded )
		{
			check( vkQueueWaitIdle( queue ) );
		}
		struct staging {
			VkDevice d;
			VkCommandPool p;
			VkBuffer buffer{ };
			VkDeviceMemory memory{ };
			VkCommandBuffer command{ };
			~staging( )
			{
				if ( command )
				{
					vkFreeCommandBuffers( d, p, 1, &command );
				}
				if ( buffer )
				{
					vkDestroyBuffer( d, buffer, nullptr );
				}
				if ( memory )
				{
					vkFreeMemory( d, memory, nullptr );
				}
			}
		} upload{ device, pool };

		std::vector<std::uint8_t> mip_pixels( pixels, pixels + std::size_t( width ) * height * 4 );
		std::vector<VkBufferImageCopy> copies;
		int mw = width, mh = height;
		std::size_t offset = 0;
		for ( uint32_t level = 0; level < t.mip_levels; level++ )
		{
			VkBufferImageCopy region{ };
			region.bufferOffset = offset;
			region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 };
			region.imageExtent = { uint32_t( mw ), uint32_t( mh ), 1 };
			copies.push_back( region );
			if ( level + 1 == t.mip_levels )
			{
				break;
			}
			const int nw = std::max( 1, mw / 2 ), nh = std::max( 1, mh / 2 );
			const auto next = mip_pixels.size( );
			mip_pixels.resize( next + std::size_t( nw ) * nh * 4 );
			for ( int y = 0; y < nh; y++ )
			{
				for ( int x = 0; x < nw; x++ )
				{
					for ( int c = 0; c < 4; c++ )
					{
						unsigned sum = 0;
						for ( int dy = 0; dy < 2; dy++ )
						{
							for ( int dx = 0; dx < 2; dx++ )
							{
								sum += mip_pixels[ offset +
												   ( std::size_t( std::min( mh - 1, y * 2 + dy ) ) * mw +
													 std::min( mw - 1, x * 2 + dx ) ) *
													   4 +
												   c ];
							}
						}
						mip_pixels[ next + ( std::size_t( y ) * nw + x ) * 4 + c ] = uint8_t( ( sum + 2 ) / 4 );
					}
				}
			}
			offset = next;
			mw = nw;
			mh = nh;
		}
		VkDeviceSize bytes = mip_pixels.size( );
		VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		bi.size = bytes;
		bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
		check( vkCreateBuffer( device, &bi, nullptr, &upload.buffer ) );
		VkMemoryRequirements req;
		vkGetBufferMemoryRequirements( device, upload.buffer, &req );
		VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		ai.allocationSize = req.size;
		ai.memoryTypeIndex = memory_type( req.memoryTypeBits,
										  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
		check( vkAllocateMemory( device, &ai, nullptr, &upload.memory ) );
		check( vkBindBufferMemory( device, upload.buffer, upload.memory, 0 ) );
		void* mapped;
		check( vkMapMemory( device, upload.memory, 0, bytes, 0, &mapped ) );
		std::memcpy( mapped, mip_pixels.data( ), bytes );
		vkUnmapMemory( device, upload.memory );
		VkCommandBufferAllocateInfo ca{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
		ca.commandPool = pool;
		ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		ca.commandBufferCount = 1;
		check( vkAllocateCommandBuffers( device, &ca, &upload.command ) );
		VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
		begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		check( vkBeginCommandBuffer( upload.command, &begin ) );
		VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
		barrier.image = t.image;
		barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, t.mip_levels, 0, 1 };
		barrier.oldLayout = t.uploaded ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
		barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		barrier.srcAccessMask = t.uploaded ? VK_ACCESS_SHADER_READ_BIT : 0;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		vkCmdPipelineBarrier( upload.command,
							  t.uploaded ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
							  VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier );
		vkCmdCopyBufferToImage( upload.command, upload.buffer, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
								copies.size( ), copies.data( ) );
		barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		vkCmdPipelineBarrier( upload.command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
							  0, nullptr, 0, nullptr, 1, &barrier );
		check( vkEndCommandBuffer( upload.command ) );
		VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &upload.command;
		check( vkQueueSubmit( queue, 1, &submit, VK_NULL_HANDLE ) );
		check( vkQueueWaitIdle( queue ) );
		t.uploaded = true;
	}
} // namespace xdraw
