
// ================================================================================
// Bot: @imguisource_bot | TG: @ImGui_Source_FIXNEY & @il2cpp_src
// ================================================================================

#include <external/xdraw/glow.hpp>
#include <core/rendering/blur_spirv.hpp>
#include <external/imgui/backends/imgui_impl_vulkan.h>
#include <array>
#include <algorithm>
#include <stdexcept>
namespace xdraw {
	namespace {
		constexpr std::array<unsigned, 5> sources{ 0, 1, 2, 3, 2 }, targets{ 1, 2, 3, 2, 1 };
		struct glow_state {
			VkDevice device{ };
			VkExtent2D extent{ };
			VkRenderPass pass{ };
			VkFramebuffer framebuffer{ };
			VkPipeline draw{ }, add{ }, compute{ };
			VkPipelineLayout layout{ };
			VkShaderModule shader{ };
			VkDescriptorSetLayout descriptor_layout{ };
			VkDescriptorPool pool{ };
			std::array<VkDescriptorSet, 5> sets{ };
			std::array<std::shared_ptr<texture>, 4> images;
			std::shared_ptr<texture> result;
		} glow;
		void check( VkResult r )
		{
			if ( r != VK_SUCCESS )
			{
				throw std::runtime_error( "Vulkan glow result " + std::to_string( r ) );
			}
		}
		void transition( VkCommandBuffer cmd, VkImage image, VkImageLayout before, VkImageLayout after,
						 VkAccessFlags read, VkAccessFlags write, VkPipelineStageFlags from, VkPipelineStageFlags to )
		{
			VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			b.srcAccessMask = read;
			b.dstAccessMask = write;
			b.oldLayout = before;
			b.newLayout = after;
			b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.image = image;
			b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdPipelineBarrier( cmd, from, to, 0, 0, nullptr, 0, nullptr, 1, &b );
		}
	} // namespace
	void shutdown_glow( )
	{
		if ( !glow.device )
		{
			return;
		}
		const auto d = glow.device;
		if ( glow.framebuffer )
		{
			vkDestroyFramebuffer( d, glow.framebuffer, nullptr );
		}
		for ( auto pipeline : { glow.draw, glow.add, glow.compute } )
		{
			if ( pipeline )
			{
				vkDestroyPipeline( d, pipeline, nullptr );
			}
		}
		if ( glow.pass )
		{
			vkDestroyRenderPass( d, glow.pass, nullptr );
		}
		if ( glow.layout )
		{
			vkDestroyPipelineLayout( d, glow.layout, nullptr );
		}
		if ( glow.shader )
		{
			vkDestroyShaderModule( d, glow.shader, nullptr );
		}
		if ( glow.pool )
		{
			vkDestroyDescriptorPool( d, glow.pool, nullptr );
		}
		if ( glow.descriptor_layout )
		{
			vkDestroyDescriptorSetLayout( d, glow.descriptor_layout, nullptr );
		}
		glow.result.reset( );
		glow.images = { };
		glow = { };
	}
	void prepare_glow( VkRenderPass main_pass, VkExtent2D extent )
	{
		if ( !extent.width || !extent.height || extent.width > 16384 || extent.height > 16384 )
		{
			throw std::runtime_error( "Invalid glow extent" );
		}
		if ( glow.draw && glow.extent.width == extent.width && glow.extent.height == extent.height )
		{
			return;
		}

		if ( glow.device )
		{
			wait_renderer_idle( );
			shutdown_glow( );
		}
		glow.device = current_renderer( ).device;
		glow.extent = extent;
		auto d = glow.device;
		try
		{
			glow.images[ 0 ] = create_render_texture(
				extent.width, extent.height, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT );
			auto w = extent.width, h = extent.height;
			for ( unsigned i = 1; i < 4; i++ )
			{
				w = std::max( 1u, w / 2 );
				h = std::max( 1u, h / 2 );
				glow.images[ i ] = create_render_texture(
					w, h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT );
			}
			glow.result = create_render_texture( glow.images[ 1 ]->width, glow.images[ 1 ]->height,
												 VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
												 ImGui_ImplVulkan_VelocitySRGBTarget( ) ? VK_FORMAT_R8G8B8A8_SRGB
																						: VK_FORMAT_R8G8B8A8_UNORM );
			VkAttachmentDescription color{ };
			color.format = VK_FORMAT_R8G8B8A8_UNORM;
			color.samples = VK_SAMPLE_COUNT_1_BIT;
			color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
			color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			color.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
			VkAttachmentReference reference{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
			VkSubpassDescription sub{ };
			sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
			sub.colorAttachmentCount = 1;
			sub.pColorAttachments = &reference;
			std::array<VkSubpassDependency, 2> dep{ };
			dep[ 0 ].srcSubpass = VK_SUBPASS_EXTERNAL;
			dep[ 0 ].dstSubpass = 0;
			dep[ 0 ].srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
			dep[ 0 ].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dep[ 0 ].srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			dep[ 0 ].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			dep[ 1 ].srcSubpass = 0;
			dep[ 1 ].dstSubpass = VK_SUBPASS_EXTERNAL;
			dep[ 1 ].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
			dep[ 1 ].dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
			dep[ 1 ].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			dep[ 1 ].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			VkRenderPassCreateInfo pass{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
			pass.attachmentCount = 1;
			pass.pAttachments = &color;
			pass.subpassCount = 1;
			pass.pSubpasses = &sub;
			pass.dependencyCount = dep.size( );
			pass.pDependencies = dep.data( );
			check( vkCreateRenderPass( d, &pass, nullptr, &glow.pass ) );
			VkFramebufferCreateInfo fb{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
			fb.renderPass = glow.pass;
			fb.attachmentCount = 1;
			fb.pAttachments = &glow.images[ 0 ]->view;
			fb.width = extent.width;
			fb.height = extent.height;
			fb.layers = 1;
			check( vkCreateFramebuffer( d, &fb, nullptr, &glow.framebuffer ) );
			glow.draw = ImGui_ImplVulkan_CreateVelocityPipeline( glow.pass, false, true );
			glow.add = ImGui_ImplVulkan_CreateVelocityPipeline( main_pass, true, false );
			if ( !glow.draw || !glow.add )
			{
				throw std::runtime_error( "Unable to create glow graphics pipelines" );
			}
			std::array<VkDescriptorSetLayoutBinding, 2> bindings{
				{ { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
				  { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr } }
			};
			VkDescriptorSetLayoutCreateInfo desc{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
			desc.bindingCount = bindings.size( );
			desc.pBindings = bindings.data( );
			check( vkCreateDescriptorSetLayout( d, &desc, nullptr, &glow.descriptor_layout ) );
			std::array<VkDescriptorPoolSize, 2> sizes{ { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 },
														 { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 5 } } };
			VkDescriptorPoolCreateInfo pool{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
			pool.maxSets = 5;
			pool.poolSizeCount = sizes.size( );
			pool.pPoolSizes = sizes.data( );
			check( vkCreateDescriptorPool( d, &pool, nullptr, &glow.pool ) );
			std::array<VkDescriptorSetLayout, 5> layouts;
			layouts.fill( glow.descriptor_layout );
			VkDescriptorSetAllocateInfo alloc{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			alloc.descriptorPool = glow.pool;
			alloc.descriptorSetCount = 5;
			alloc.pSetLayouts = layouts.data( );
			check( vkAllocateDescriptorSets( d, &alloc, glow.sets.data( ) ) );
			for ( unsigned i = 0; i < 5; i++ )
			{
				const auto& src = *glow.images[ sources[ i ] ];
				const auto& dst = *glow.images[ targets[ i ] ];
				std::array<VkDescriptorImageInfo, 2> images{
					{ { src.sampler, src.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
					  { VK_NULL_HANDLE, dst.view, VK_IMAGE_LAYOUT_GENERAL } }
				};
				std::array<VkWriteDescriptorSet, 2> writes{ };
				for ( unsigned j = 0; j < 2; j++ )
				{
					auto& v = writes[ j ];
					v.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
					v.dstSet = glow.sets[ i ];
					v.dstBinding = j;
					v.descriptorCount = 1;
					v.descriptorType = j ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
					v.pImageInfo = &images[ j ];
				}
				vkUpdateDescriptorSets( d, writes.size( ), writes.data( ), 0, nullptr );
			}
			VkPushConstantRange push{ VK_SHADER_STAGE_COMPUTE_BIT, 0, 12 };
			VkPipelineLayoutCreateInfo layout{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			layout.setLayoutCount = 1;
			layout.pSetLayouts = &glow.descriptor_layout;
			layout.pushConstantRangeCount = 1;
			layout.pPushConstantRanges = &push;
			check( vkCreatePipelineLayout( d, &layout, nullptr, &glow.layout ) );
			VkShaderModuleCreateInfo shader{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
			shader.codeSize = sizeof( blur_shader );
			shader.pCode = blur_shader;
			check( vkCreateShaderModule( d, &shader, nullptr, &glow.shader ) );
			VkComputePipelineCreateInfo compute{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
			compute.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			compute.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
			compute.stage.module = glow.shader;
			compute.stage.pName = "main";
			compute.layout = glow.layout;
			check( vkCreateComputePipelines( d, VK_NULL_HANDLE, 1, &compute, nullptr, &glow.compute ) );
		}
		catch ( ... )
		{
			shutdown_glow( );
			throw;
		}
	}
	texture* glow_texture( )
	{
		return glow.result.get( );
	}
	void begin_glow( const ImDrawList*, const ImDrawCmd* marker )
	{
		const auto& c = *static_cast<const glow_callback_context*>( marker->UserCallbackData );
		vkCmdEndRenderPass( c.command );
		VkMemoryBarrier reuse{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		reuse.srcAccessMask = reuse.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		vkCmdPipelineBarrier( c.command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1,
							  &reuse, 0, nullptr, 0, nullptr );
		VkClearValue clear{ };
		VkRenderPassBeginInfo pass{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
		pass.renderPass = glow.pass;
		pass.framebuffer = glow.framebuffer;
		pass.renderArea.extent = glow.extent;
		pass.clearValueCount = 1;
		pass.pClearValues = &clear;
		vkCmdBeginRenderPass( c.command, &pass, VK_SUBPASS_CONTENTS_INLINE );
		vkCmdBindPipeline( c.command, VK_PIPELINE_BIND_POINT_GRAPHICS, glow.draw );
	}
	void composite_glow( const ImDrawList*, const ImDrawCmd* marker )
	{
		const auto& c = *static_cast<const glow_callback_context*>( marker->UserCallbackData );
		auto cmd = c.command;
		vkCmdEndRenderPass( cmd );
		vkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, glow.compute );
		std::array<bool, 4> written{ };
		for ( unsigned i = 0; i < 5; i++ )
		{
			const auto& src = *glow.images[ sources[ i ] ];
			const auto& dst = *glow.images[ targets[ i ] ];
			const bool used = written[ targets[ i ] ];
			transition( cmd, dst.image, used ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
						VK_IMAGE_LAYOUT_GENERAL, used ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_SHADER_WRITE_BIT,
						used ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
						VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			vkCmdBindDescriptorSets( cmd, VK_PIPELINE_BIND_POINT_COMPUTE, glow.layout, 0, 1, &glow.sets[ i ], 0,
									 nullptr );
			struct {
				float x, y;
				std::uint32_t up;
			} params{ 1.f / src.width, 1.f / src.height, i >= 3 ? 1u : 0u };
			vkCmdPushConstants( cmd, glow.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( params ), &params );
			vkCmdDispatch( cmd, ( dst.width + 7 ) / 8, ( dst.height + 7 ) / 8, 1 );
			transition( cmd, dst.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
						VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
						VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			written[ targets[ i ] ] = true;
		}

		const auto& out = *glow.images[ 1 ];
		transition( cmd, out.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT );
		transition( cmd, glow.result->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		VkImageCopy copy{ };
		copy.srcSubresource = copy.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		copy.extent = { unsigned( out.width ), unsigned( out.height ), 1 };
		vkCmdCopyImage( cmd, out.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, glow.result->image,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );
		transition( cmd, glow.result->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );

		vkCmdBeginRenderPass( cmd, c.resume, VK_SUBPASS_CONTENTS_INLINE );
		vkCmdBindPipeline( cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, glow.add );
	}
} // namespace xdraw
