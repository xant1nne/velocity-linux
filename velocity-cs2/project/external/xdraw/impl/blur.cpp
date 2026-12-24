
// ================================================================================
// Find more on @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#include <external/xdraw/blur.hpp>
#include <core/rendering/blur_spirv.hpp>
#include <array>
#include <stdexcept>
namespace xdraw {
	namespace {
		constexpr unsigned pass_count = 7;
		constexpr std::array<unsigned, pass_count> sources{ 0, 1, 2, 3, 4, 3, 2 }, targets{ 1, 2, 3, 4, 3, 2, 1 };
		struct blur_state {
			VkDevice device{ };
			VkDescriptorSetLayout descriptor_layout{ };
			VkDescriptorPool pool{ };
			VkPipelineLayout layout{ };
			VkPipeline pipeline{ };
			VkShaderModule shader{ };
			std::array<std::shared_ptr<texture>, 5> images;
			std::shared_ptr<texture> result;
			std::array<VkDescriptorSet, pass_count> sets{ };
		} blur;
		void check( VkResult result )
		{
			if ( result != VK_SUCCESS )
			{
				throw std::runtime_error( "Vulkan blur result " + std::to_string( result ) );
			}
		}
		void transition( VkCommandBuffer command, VkImage image, VkImageLayout old_layout, VkImageLayout new_layout,
						 VkAccessFlags source, VkAccessFlags destination, VkPipelineStageFlags source_stage,
						 VkPipelineStageFlags destination_stage )
		{
			VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			barrier.srcAccessMask = source;
			barrier.dstAccessMask = destination;
			barrier.oldLayout = old_layout;
			barrier.newLayout = new_layout;
			barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			barrier.image = image;
			barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdPipelineBarrier( command, source_stage, destination_stage, 0, 0, nullptr, 0, nullptr, 1, &barrier );
		}
	} // namespace
	void initialize_blur( VkDevice device, VkExtent2D extent, VkFormat format )
	{
		shutdown_blur( );
		blur.device = device;
		try
		{

			const bool bgr = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
			const bool srgb = format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_B8G8R8A8_SRGB;
			blur.images[ 0 ] = create_render_texture( extent.width, extent.height,
													  VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
													  bgr ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R8G8B8A8_UNORM );
			unsigned w = extent.width, h = extent.height;
			for ( unsigned i = 1; i < 5; i++ )
			{
				w = std::max( 1u, w / 2 );
				h = std::max( 1u, h / 2 );
				blur.images[ i ] = create_render_texture(
					w, h, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT );
			}
			blur.result = create_render_texture( blur.images[ 1 ]->width, blur.images[ 1 ]->height,
												 VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
												 srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM );
			std::array<VkDescriptorSetLayoutBinding, 2> bindings{ };
			bindings[ 0 ] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
			bindings[ 1 ] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
			VkDescriptorSetLayoutCreateInfo descriptor{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
			descriptor.bindingCount = bindings.size( );
			descriptor.pBindings = bindings.data( );
			check( vkCreateDescriptorSetLayout( device, &descriptor, nullptr, &blur.descriptor_layout ) );
			std::array<VkDescriptorPoolSize, 2> sizes{ { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, pass_count },
														 { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, pass_count } } };
			VkDescriptorPoolCreateInfo pool{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
			pool.maxSets = pass_count;
			pool.poolSizeCount = sizes.size( );
			pool.pPoolSizes = sizes.data( );
			check( vkCreateDescriptorPool( device, &pool, nullptr, &blur.pool ) );
			std::array<VkDescriptorSetLayout, pass_count> layouts{ };
			layouts.fill( blur.descriptor_layout );
			VkDescriptorSetAllocateInfo allocate{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			allocate.descriptorPool = blur.pool;
			allocate.descriptorSetCount = layouts.size( );
			allocate.pSetLayouts = layouts.data( );
			check( vkAllocateDescriptorSets( device, &allocate, blur.sets.data( ) ) );
			for ( unsigned i = 0; i < pass_count; i++ )
			{
				const auto& input = *blur.images[ sources[ i ] ];
				const auto& output = *blur.images[ targets[ i ] ];
				VkDescriptorImageInfo source{ input.sampler, input.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
					target{ VK_NULL_HANDLE, output.view, VK_IMAGE_LAYOUT_GENERAL };
				std::array<VkWriteDescriptorSet, 2> writes{ };
				for ( unsigned j = 0; j < 2; j++ )
				{
					writes[ j ].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
					writes[ j ].dstSet = blur.sets[ i ];
					writes[ j ].dstBinding = j;
					writes[ j ].descriptorCount = 1;
					writes[ j ].descriptorType =
						j ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
					writes[ j ].pImageInfo = j ? &target : &source;
				}
				vkUpdateDescriptorSets( device, writes.size( ), writes.data( ), 0, nullptr );
			}
			VkPushConstantRange push{ VK_SHADER_STAGE_COMPUTE_BIT, 0, 12 };
			VkPipelineLayoutCreateInfo layout{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			layout.setLayoutCount = 1;
			layout.pSetLayouts = &blur.descriptor_layout;
			layout.pushConstantRangeCount = 1;
			layout.pPushConstantRanges = &push;
			check( vkCreatePipelineLayout( device, &layout, nullptr, &blur.layout ) );
			VkShaderModuleCreateInfo shader{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
			shader.codeSize = sizeof( blur_shader );
			shader.pCode = blur_shader;
			check( vkCreateShaderModule( device, &shader, nullptr, &blur.shader ) );
			VkComputePipelineCreateInfo pipeline{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
			pipeline.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
			pipeline.stage.module = blur.shader;
			pipeline.stage.pName = "main";
			pipeline.layout = blur.layout;
			check( vkCreateComputePipelines( device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &blur.pipeline ) );
		}
		catch ( ... )
		{
			shutdown_blur( );
			throw;
		}
	}
	void shutdown_blur( )
	{
		if ( !blur.device )
		{
			return;
		}
		auto device = blur.device;
		if ( blur.pipeline )
		{
			vkDestroyPipeline( device, blur.pipeline, nullptr );
		}
		if ( blur.shader )
		{
			vkDestroyShaderModule( device, blur.shader, nullptr );
		}
		if ( blur.layout )
		{
			vkDestroyPipelineLayout( device, blur.layout, nullptr );
		}
		if ( blur.pool )
		{
			vkDestroyDescriptorPool( device, blur.pool, nullptr );
		}
		if ( blur.descriptor_layout )
		{
			vkDestroyDescriptorSetLayout( device, blur.descriptor_layout, nullptr );
		}
		blur.images = { };
		blur.result.reset( );
		blur = { };
	}
	texture* background_blur_texture( )
	{
		return blur.pipeline ? blur.result.get( ) : nullptr;
	}
	void record_background_blur( VkCommandBuffer command, VkImage image, VkExtent2D extent, VkImageLayout layout )
	{
		if ( !blur.pipeline )
		{
			return;
		}

		VkMemoryBarrier reuse{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		reuse.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		reuse.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1,
							  &reuse, 0, nullptr, 0, nullptr );
		const auto input = blur.images[ 0 ]->image;
		transition( command, image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
					VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		transition( command, input, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		VkImageCopy copy{ };
		copy.srcSubresource = copy.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		copy.extent = { extent.width, extent.height, 1 };
		vkCmdCopyImage( command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, input,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );
		transition( command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout, VK_ACCESS_TRANSFER_READ_BIT, 0,
					VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT );
		transition( command, input, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
					VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
		vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_COMPUTE, blur.pipeline );
		std::array<bool, 5> written{ };
		written[ 0 ] = true;
		for ( unsigned i = 0; i < pass_count; i++ )
		{
			const auto& source = *blur.images[ sources[ i ] ];
			const auto& output = *blur.images[ targets[ i ] ];
			const bool reused = written[ targets[ i ] ];
			transition( command, output.image,
						reused ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
						VK_IMAGE_LAYOUT_GENERAL, reused ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_SHADER_WRITE_BIT,
						reused ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
						VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_COMPUTE, blur.layout, 0, 1, &blur.sets[ i ], 0,
									 nullptr );
			struct {
				float x, y;
				uint32_t up;
			} params{ 1.f / source.width, 1.f / source.height, i >= 4 ? 1u : 0u };
			vkCmdPushConstants( command, blur.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( params ), &params );
			vkCmdDispatch( command, ( output.width + 7 ) / 8, ( output.height + 7 ) / 8, 1 );
			transition( command, output.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
						VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
						VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			written[ targets[ i ] ] = true;
		}
		const auto& output = *blur.images[ 1 ];
		transition( command, output.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
					VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
					VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		transition( command, blur.result->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		copy.extent = { unsigned( output.width ), unsigned( output.height ), 1 };
		vkCmdCopyImage( command, output.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, blur.result->image,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );
		transition( command, blur.result->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );
	}
} // namespace xdraw
