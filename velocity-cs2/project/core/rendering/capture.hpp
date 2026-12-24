
// ================================================================================
// Наш телеграм бот: t.me/imguisource_bot
// Наш канал ImGui Source: t.me/ImGui_Source_FIXNEY
// Второй канал shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <external/xdraw/xdraw.hpp>
#include <core/rendering/render_pass.hpp>
#include <core/systems/model_preview.hpp>
#include <fstream>
#include <stdexcept>
namespace velocity {

	inline void capture_gui( VkPhysicalDevice physical, VkDevice device, VkQueue queue, std::uint32_t family,
							 VkFormat format, int width, int height, const char* path,
							 VkImage presented_image = VK_NULL_HANDLE )
	{
		if ( width <= 0 || height <= 0 || width > 16384 || height > 16384 )
		{
			throw std::runtime_error( "Invalid capture extent" );
		}
		const bool bgr = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
		if ( !bgr && format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB )
		{
			throw std::runtime_error( "Capture needs an RGBA surface format" );
		}
		auto check = []( VkResult result ) {
			if ( result != VK_SUCCESS )
			{
				throw std::runtime_error( "GUI capture Vulkan result " + std::to_string( result ) );
			}
		};
		struct resources {
			VkDevice device;
			VkImage image{ };
			VkDeviceMemory image_memory{ }, buffer_memory{ };
			VkImageView view{ };
			VkFramebuffer framebuffer{ };
			VkRenderPass pass{ };
			VkBuffer buffer{ };
			VkCommandPool pool{ };
			~resources( )
			{
				vkDeviceWaitIdle( device );
				if ( pool )
				{
					vkDestroyCommandPool( device, pool, nullptr );
				}
				if ( buffer )
				{
					vkDestroyBuffer( device, buffer, nullptr );
				}
				if ( buffer_memory )
				{
					vkFreeMemory( device, buffer_memory, nullptr );
				}
				if ( framebuffer )
				{
					vkDestroyFramebuffer( device, framebuffer, nullptr );
				}
				if ( pass )
				{
					vkDestroyRenderPass( device, pass, nullptr );
				}
				if ( view )
				{
					vkDestroyImageView( device, view, nullptr );
				}
				if ( image )
				{
					vkDestroyImage( device, image, nullptr );
				}
				if ( image_memory )
				{
					vkFreeMemory( device, image_memory, nullptr );
				}
			}
		} out{ device };
		VkPhysicalDeviceMemoryProperties properties;
		vkGetPhysicalDeviceMemoryProperties( physical, &properties );
		auto type = [ & ]( std::uint32_t bits, VkMemoryPropertyFlags flags ) {
			for ( std::uint32_t i = 0; i < properties.memoryTypeCount; i++ )
			{
				if ( ( bits & ( 1u << i ) ) && ( properties.memoryTypes[ i ].propertyFlags & flags ) == flags )
				{
					return i;
				}
			}
			throw std::runtime_error( "Capture memory unavailable" );
		};
		check( vkQueueWaitIdle( queue ) );
		VkImageCreateInfo image{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		image.imageType = VK_IMAGE_TYPE_2D;
		image.format = format;
		image.extent = { std::uint32_t( width ), std::uint32_t( height ), 1 };
		image.mipLevels = image.arrayLayers = 1;
		image.samples = VK_SAMPLE_COUNT_1_BIT;
		image.tiling = VK_IMAGE_TILING_OPTIMAL;
		image.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		check( vkCreateImage( device, &image, nullptr, &out.image ) );
		VkMemoryRequirements requirements;
		vkGetImageMemoryRequirements( device, out.image, &requirements );
		VkMemoryAllocateInfo memory{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		memory.allocationSize = requirements.size;
		memory.memoryTypeIndex = type( requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
		check( vkAllocateMemory( device, &memory, nullptr, &out.image_memory ) );
		check( vkBindImageMemory( device, out.image, out.image_memory, 0 ) );
		VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		view.image = out.image;
		view.viewType = VK_IMAGE_VIEW_TYPE_2D;
		view.format = format;
		view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		check( vkCreateImageView( device, &view, nullptr, &out.view ) );
		VkAttachmentDescription attachment{ };
		attachment.format = format;
		attachment.samples = VK_SAMPLE_COUNT_1_BIT;
		attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		attachment.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
		VkAttachmentReference reference{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
		VkSubpassDescription subpass{ };
		subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		subpass.colorAttachmentCount = 1;
		subpass.pColorAttachments = &reference;
		const auto dependencies = xdraw::gui_render_dependencies( );
		VkRenderPassCreateInfo pass{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
		pass.attachmentCount = 1;
		pass.pAttachments = &attachment;
		pass.subpassCount = 1;
		pass.pSubpasses = &subpass;
		pass.dependencyCount = dependencies.size( );
		pass.pDependencies = dependencies.data( );
		check( vkCreateRenderPass( device, &pass, nullptr, &out.pass ) );
		VkFramebufferCreateInfo framebuffer{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
		framebuffer.renderPass = out.pass;
		framebuffer.attachmentCount = 1;
		framebuffer.pAttachments = &out.view;
		framebuffer.width = width;
		framebuffer.height = height;
		framebuffer.layers = 1;
		check( vkCreateFramebuffer( device, &framebuffer, nullptr, &out.framebuffer ) );
		const VkDeviceSize byte_count = VkDeviceSize( width ) * height * 4;
		VkBufferCreateInfo buffer{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		buffer.size = byte_count;
		buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		check( vkCreateBuffer( device, &buffer, nullptr, &out.buffer ) );
		vkGetBufferMemoryRequirements( device, out.buffer, &requirements );
		memory.allocationSize = requirements.size;
		memory.memoryTypeIndex = type( requirements.memoryTypeBits,
									   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT );
		check( vkAllocateMemory( device, &memory, nullptr, &out.buffer_memory ) );
		check( vkBindBufferMemory( device, out.buffer, out.buffer_memory, 0 ) );
		VkCommandPoolCreateInfo pool{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
		pool.queueFamilyIndex = family;
		check( vkCreateCommandPool( device, &pool, nullptr, &out.pool ) );
		VkCommandBuffer command;
		VkCommandBufferAllocateInfo allocate{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
		allocate.commandPool = out.pool;
		allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		allocate.commandBufferCount = 1;
		check( vkAllocateCommandBuffers( device, &allocate, &command ) );
		VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
		begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		check( vkBeginCommandBuffer( command, &begin ) );
		VkClearValue clear{ };
		clear.color = { { .045f, .045f, .065f, 1.f } };
		VkRenderPassBeginInfo render{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
		render.renderPass = out.pass;
		render.framebuffer = out.framebuffer;
		render.renderArea.extent = { std::uint32_t( width ), std::uint32_t( height ) };
		render.clearValueCount = 1;
		render.pClearValues = &clear;
		if ( presented_image )
		{
			VkImageMemoryBarrier scene{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			scene.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
			scene.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			scene.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			scene.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			scene.srcQueueFamilyIndex = scene.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			scene.image = presented_image;
			scene.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
								  nullptr, 0, nullptr, 1, &scene );
		}
		else
		{
			native_preview::g_preview.record( command );
			vkCmdBeginRenderPass( command, &render, VK_SUBPASS_CONTENTS_INLINE );
			xdraw::render( command, &render );
			vkCmdEndRenderPass( command );
		}
		VkBufferImageCopy copy{ };
		copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		copy.imageExtent = { std::uint32_t( width ), std::uint32_t( height ), 1 };
		vkCmdCopyImageToBuffer( command, presented_image ? presented_image : out.image,
								VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, out.buffer, 1, &copy );
		if ( presented_image )
		{
			VkImageMemoryBarrier scene{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			scene.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			scene.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			scene.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
			scene.srcQueueFamilyIndex = scene.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			scene.image = presented_image;
			scene.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
								  nullptr, 0, nullptr, 1, &scene );
		}
		VkBufferMemoryBarrier barrier{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.buffer = out.buffer;
		barrier.size = VK_WHOLE_SIZE;
		vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1,
							  &barrier, 0, nullptr );
		check( vkEndCommandBuffer( command ) );
		VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &command;
		check( vkQueueSubmit( queue, 1, &submit, VK_NULL_HANDLE ) );
		check( vkQueueWaitIdle( queue ) );
		void* mapping;
		check( vkMapMemory( device, out.buffer_memory, 0, byte_count, 0, &mapping ) );
		std::vector<char> pixels( std::size_t( width ) * height * 3 );
		const auto* rgba = static_cast<const char*>( mapping );
		for ( std::size_t i = 0; i < pixels.size( ) / 3; i++ )
		{
			pixels[ i * 3 ] = rgba[ i * 4 + ( bgr ? 2 : 0 ) ];
			pixels[ i * 3 + 1 ] = rgba[ i * 4 + 1 ];
			pixels[ i * 3 + 2 ] = rgba[ i * 4 + ( bgr ? 0 : 2 ) ];
		}
		vkUnmapMemory( device, out.buffer_memory );
		std::ofstream file( path, std::ios::binary );
		file << "P6\n" << width << ' ' << height << "\n255\n";
		file.write( pixels.data( ), pixels.size( ) );
		if ( !file )
		{
			throw std::runtime_error( "Unable to write GUI capture" );
		}
	}
} // namespace velocity
