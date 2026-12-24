
// ================================================================================
// Package distributed via @imguisource_bot
// Channel ImGui Source: @ImGui_Source_FIXNEY
// Channel shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/systems/animated_scene.hpp>
#include <utilities/model_animation.hpp>
#include <utilities/preview_weapon.hpp>
#include <utilities/viewmodel_sequence.hpp>
#include <core/rendering/preview_visuals.hpp>
#include <core/rendering/model_shaders_spirv.hpp>
#include <bit>
#include <cstring>
namespace native_preview {
	namespace {
		using namespace model_animation;
		void check( VkResult r )
		{
			if ( r != VK_SUCCESS )
			{
				throw std::runtime_error( "Model Vulkan result " + std::to_string( r ) );
			}
		}
		struct buffer {
			VkDevice device{ };
			VkBuffer handle{ };
			VkDeviceMemory memory{ };
			~buffer( )
			{
				if ( handle )
				{
					vkDestroyBuffer( device, handle, nullptr );
				}
				if ( memory )
				{
					vkFreeMemory( device, memory, nullptr );
				}
			}
		};
		struct target {
			VkDevice device{ };
			VkImage image{ };
			VkDeviceMemory memory{ };
			VkImageView view{ };
			~target( )
			{
				if ( view )
				{
					vkDestroyImageView( device, view, nullptr );
				}
				if ( image )
				{
					vkDestroyImage( device, image, nullptr );
				}
				if ( memory )
				{
					vkFreeMemory( device, memory, nullptr );
				}
			}
		};
		void image_barrier( VkCommandBuffer command, VkImage image, VkImageLayout before, VkImageLayout after,
							unsigned base = 0, unsigned count = 1 )
		{
			VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			b.srcAccessMask =
				before == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			b.oldLayout = before;
			b.newLayout = after;
			b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.image = image;
			b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, base, count, 0, 1 };
			vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
								  nullptr, 0, nullptr, 1, &b );
		}
		struct push_constants {
			XMFLOAT4X4 camera;
			XMFLOAT4 flags;
			XMFLOAT4 eye;
			XMFLOAT4 tint;
			XMFLOAT4 control;
		};

		struct gpu_part {
			std::unique_ptr<buffer> vertices, indices, bones;
			std::array<std::shared_ptr<xdraw::texture>, 4> textures;
			VkDescriptorSet descriptor{ };
			const model_thumbnail::part* source{ };
			const rig* skeleton{ };
			bool weapon{ };
		};
	} // namespace
	struct animated_scene::implementation {
		static constexpr unsigned width = 576, height = 768;
		xdraw::renderer_context context{ xdraw::current_renderer( ) };
		VkDevice device{ context.device };
		std::shared_ptr<const actor> model;
		std::shared_ptr<const library> assets;
		std::shared_ptr<const preview_weapon> selected_weapon;
		std::shared_ptr<const viewmodel_sequence> viewmodel;
		std::vector<gpu_part> parts;
		std::vector<XMFLOAT4X4> posed, weapon_pose;
		XMMATRIX attachment{ XMMatrixIdentity( ) };
		bool draw_weapon{ };
		visual_options options;
		float prepared_time{ };
		push_constants prepared_camera{ };
		std::array<float, 4> projected_bounds{ };
		std::vector<std::array<float, 4>> skeleton_lines;
		std::array<std::shared_ptr<xdraw::texture>, 2> effects;
		std::shared_ptr<xdraw::texture> output;
		std::unique_ptr<target> color, depth;
		VkImageView output_view{ };
		VkRenderPass pass{ };
		VkFramebuffer framebuffer{ };
		VkDescriptorSetLayout descriptor_layout{ }, straight_descriptor_layout{ };
		VkDescriptorPool descriptors{ };
		VkDescriptorSet straight_descriptor{ };
		VkPipelineLayout layout{ }, straight_layout{ };
		std::array<VkPipeline, 6> pipelines{ };
		VkPipeline straight{ };
		VkSampler sampler{ };
		std::shared_ptr<xdraw::texture> glow, glow_temp;
		VkImageView glow_view{ };
		VkFramebuffer glow_framebuffer{ };
		VkDescriptorSet glow_straight{ }, bloom_sets[ 2 ]{ };
		VkDescriptorSetLayout bloom_descriptor{ };
		VkPipelineLayout bloom_layout{ };
		VkPipeline bloom{ };
		VkSampleCountFlagBits samples{ VK_SAMPLE_COUNT_1_BIT };
		implementation( std::shared_ptr<const actor> m, std::shared_ptr<const library> a,
						std::shared_ptr<const preview_weapon> w, std::shared_ptr<const viewmodel_sequence> vm )
			: model( std::move( m ) ), assets( std::move( a ) ), selected_weapon( std::move( w ) ), viewmodel( std::move(vm) )
		{
		}
		~implementation( )
		{
			if ( glow_framebuffer )
			{
				vkDestroyFramebuffer( device, glow_framebuffer, nullptr );
			}
			if ( glow_view )
			{
				vkDestroyImageView( device, glow_view, nullptr );
			}
			if ( bloom )
			{
				vkDestroyPipeline( device, bloom, nullptr );
			}
			if ( bloom_layout )
			{
				vkDestroyPipelineLayout( device, bloom_layout, nullptr );
			}
			if ( bloom_descriptor )
			{
				vkDestroyDescriptorSetLayout( device, bloom_descriptor, nullptr );
			}
			if ( framebuffer )
			{
				vkDestroyFramebuffer( device, framebuffer, nullptr );
			}
			for ( auto p : pipelines )
			{
				if ( p )
				{
					vkDestroyPipeline( device, p, nullptr );
				}
			}
			if ( straight )
			{
				vkDestroyPipeline( device, straight, nullptr );
			}
			if ( layout )
			{
				vkDestroyPipelineLayout( device, layout, nullptr );
			}
			if ( straight_layout )
			{
				vkDestroyPipelineLayout( device, straight_layout, nullptr );
			}
			if ( descriptors )
			{
				vkDestroyDescriptorPool( device, descriptors, nullptr );
			}
			if ( descriptor_layout )
			{
				vkDestroyDescriptorSetLayout( device, descriptor_layout, nullptr );
			}
			if ( straight_descriptor_layout )
			{
				vkDestroyDescriptorSetLayout( device, straight_descriptor_layout, nullptr );
			}
			if ( pass )
			{
				vkDestroyRenderPass( device, pass, nullptr );
			}
			if ( sampler )
			{
				vkDestroySampler( device, sampler, nullptr );
			}
			if ( output_view )
			{
				vkDestroyImageView( device, output_view, nullptr );
			}
		}
		unsigned memory_type( unsigned mask, VkMemoryPropertyFlags flags )
		{
			for ( unsigned i = 0; i < context.memory.memoryTypeCount; i++ )
			{
				if ( ( mask & ( 1u << i ) ) && ( context.memory.memoryTypes[ i ].propertyFlags & flags ) == flags )
				{
					return i;
				}
			}
			throw std::runtime_error( "Model memory type unavailable" );
		}
		std::unique_ptr<buffer> make_buffer( size_t bytes, VkBufferUsageFlags usage, const void* data = nullptr )
		{
			auto b = std::make_unique<buffer>( );
			b->device = device;
			VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
			info.size = bytes;
			info.usage = usage;
			check( vkCreateBuffer( device, &info, nullptr, &b->handle ) );
			VkMemoryRequirements req;
			vkGetBufferMemoryRequirements( device, b->handle, &req );
			VkMemoryAllocateInfo alloc{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
			alloc.allocationSize = req.size;
			alloc.memoryTypeIndex = memory_type( req.memoryTypeBits, data ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
																				VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
																		  : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
			check( vkAllocateMemory( device, &alloc, nullptr, &b->memory ) );
			check( vkBindBufferMemory( device, b->handle, b->memory, 0 ) );
			if ( data )
			{
				void* mapped;
				check( vkMapMemory( device, b->memory, 0, bytes, 0, &mapped ) );
				std::memcpy( mapped, data, bytes );
				vkUnmapMemory( device, b->memory );
			}
			return b;
		}
		std::unique_ptr<target> make_target( VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect )
		{
			auto t = std::make_unique<target>( );
			t->device = device;
			VkImageCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
			info.imageType = VK_IMAGE_TYPE_2D;
			info.extent = { width, height, 1 };
			info.mipLevels = info.arrayLayers = 1;
			info.format = format;
			info.samples = samples;
			info.tiling = VK_IMAGE_TILING_OPTIMAL;
			info.usage = usage;
			check( vkCreateImage( device, &info, nullptr, &t->image ) );
			VkMemoryRequirements req;
			vkGetImageMemoryRequirements( device, t->image, &req );
			VkMemoryAllocateInfo alloc{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
			alloc.allocationSize = req.size;
			alloc.memoryTypeIndex = memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
			check( vkAllocateMemory( device, &alloc, nullptr, &t->memory ) );
			check( vkBindImageMemory( device, t->image, t->memory, 0 ) );
			VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			view.image = t->image;
			view.viewType = VK_IMAGE_VIEW_TYPE_2D;
			view.format = format;
			view.subresourceRange = { aspect, 0, 1, 0, 1 };
			check( vkCreateImageView( device, &view, nullptr, &t->view ) );
			return t;
		}
		VkShaderModule shader( const uint32_t* code, size_t size )
		{
			VkShaderModule module;
			VkShaderModuleCreateInfo info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
			info.pCode = code;
			info.codeSize = size;
			check( vkCreateShaderModule( device, &info, nullptr, &module ) );
			return module;
		}
		void initialize( )
		{

			samples = ( context.color_samples & context.depth_samples & VK_SAMPLE_COUNT_4_BIT ) ? VK_SAMPLE_COUNT_4_BIT
																								: VK_SAMPLE_COUNT_1_BIT;
			output = xdraw::create_render_texture(
				width, height,
				VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
					VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
				VK_FORMAT_R8G8B8A8_UNORM, std::bit_width( height ), VK_FILTER_LINEAR );
			VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			view.image = output->image;
			view.viewType = VK_IMAGE_VIEW_TYPE_2D;
			view.format = VK_FORMAT_R8G8B8A8_UNORM;
			view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			check( vkCreateImageView( device, &view, nullptr, &output_view ) );
			if ( samples != VK_SAMPLE_COUNT_1_BIT )
			{
				color = make_target( VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
									 VK_IMAGE_ASPECT_COLOR_BIT );
			}
			depth = make_target( VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
								 VK_IMAGE_ASPECT_DEPTH_BIT );
			std::array<VkAttachmentDescription, 3> attachments{ };
			auto& c = attachments[ 0 ];
			c.format = VK_FORMAT_R8G8B8A8_UNORM;
			c.samples = samples;
			c.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
			c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
			c.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			c.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
			c.initialLayout = samples == VK_SAMPLE_COUNT_1_BIT ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
			c.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
			auto& d = attachments[ 1 ];
			d = c;
			d.format = VK_FORMAT_D32_SFLOAT;
			d.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
			d.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
			auto& r = attachments[ 2 ];
			r = c;
			r.samples = VK_SAMPLE_COUNT_1_BIT;
			r.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
			r.initialLayout = r.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
			VkAttachmentReference color_ref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
				depth_ref{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL },
				resolve_ref{ 2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
			VkSubpassDescription subpass{ };
			subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
			subpass.colorAttachmentCount = 1;
			subpass.pColorAttachments = &color_ref;
			subpass.pDepthStencilAttachment = &depth_ref;
			if ( color )
			{
				subpass.pResolveAttachments = &resolve_ref;
			}
			VkRenderPassCreateInfo rp{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
			rp.attachmentCount = color ? 3 : 2;
			rp.pAttachments = attachments.data( );
			rp.subpassCount = 1;
			rp.pSubpasses = &subpass;
			check( vkCreateRenderPass( device, &rp, nullptr, &pass ) );
			const std::array<VkImageView, 3> views{ color ? color->view : output_view, depth->view, output_view };
			VkFramebufferCreateInfo fb{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
			fb.renderPass = pass;
			fb.attachmentCount = rp.attachmentCount;
			fb.pAttachments = views.data( );
			fb.width = width;
			fb.height = height;
			fb.layers = 1;
			check( vkCreateFramebuffer( device, &fb, nullptr, &framebuffer ) );
			const std::array<VkDescriptorSetLayoutBinding, 7> bindings{
				{ { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr },
				  { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
				  { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
				  { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
				  { 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
				  { 5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
				  { 6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr } }
			};
			VkDescriptorSetLayoutCreateInfo dl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
			dl.bindingCount = bindings.size( );
			dl.pBindings = bindings.data( );
			check( vkCreateDescriptorSetLayout( device, &dl, nullptr, &descriptor_layout ) );
			VkDescriptorSetLayoutBinding storage{ 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT,
												  nullptr };
			dl.bindingCount = 1;
			dl.pBindings = &storage;
			check( vkCreateDescriptorSetLayout( device, &dl, nullptr, &straight_descriptor_layout ) );
			const unsigned count =
				model->parts.size( ) + ( selected_weapon ? selected_weapon->parts.size( ) : assets->revolver.size( ) );
			const std::array<VkDescriptorPoolSize, 3> sizes{ { { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, count },
													   { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count * 6 },
															   { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 6 } } };
			VkDescriptorPoolCreateInfo pool{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
			pool.maxSets = count + 4;
			pool.poolSizeCount = sizes.size( );
			pool.pPoolSizes = sizes.data( );
			check( vkCreateDescriptorPool( device, &pool, nullptr, &descriptors ) );
			VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
			si.minFilter = si.magFilter = VK_FILTER_LINEAR;
			si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
			si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
			si.maxLod = 16;
			check( vkCreateSampler( device, &si, nullptr, &sampler ) );
			for ( unsigned i = 0; i < 2; i++ )
			{
				const auto& image = (*assets->effects)[ i ];
				const unsigned w = image.w ? image.w : 1, h = image.h ? image.h : 1;
				const uint32_t white = 0xffffffff;
				effects[ i ] =
					xdraw::create_render_texture( w, h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
												  VK_FORMAT_R8G8B8A8_UNORM, 1, VK_FILTER_LINEAR );
				xdraw::update_texture(
					*effects[ i ],
					image.rgba.empty( ) ? reinterpret_cast<const uint8_t*>( &white ) : image.rgba.data( ), w, h );
			}
			upload( model->parts, model->skeleton, false );
			if ( selected_weapon )
			{
				upload( selected_weapon->parts, selected_weapon->skeleton, true );
			}
			else
			{
				upload( assets->revolver, assets->weapon, true );
			}
			VkDescriptorSetAllocateInfo allocate{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			allocate.descriptorPool = descriptors;
			allocate.descriptorSetCount = 1;
			allocate.pSetLayouts = &straight_descriptor_layout;
			check( vkAllocateDescriptorSets( device, &allocate, &straight_descriptor ) );
			VkDescriptorImageInfo image{ VK_NULL_HANDLE, output_view, VK_IMAGE_LAYOUT_GENERAL };
			VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
			write.dstSet = straight_descriptor;
			write.dstBinding = 0;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			write.pImageInfo = &image;
			vkUpdateDescriptorSets( device, 1, &write, 0, nullptr );
			VkPushConstantRange push{ VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
									  sizeof( push_constants ) };
			VkPipelineLayoutCreateInfo pl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			pl.setLayoutCount = 1;
			pl.pSetLayouts = &descriptor_layout;
			pl.pushConstantRangeCount = 1;
			pl.pPushConstantRanges = &push;
			check( vkCreatePipelineLayout( device, &pl, nullptr, &layout ) );
			pl.pSetLayouts = &straight_descriptor_layout;
			pl.pushConstantRangeCount = 0;
			pl.pPushConstantRanges = nullptr;
			check( vkCreatePipelineLayout( device, &pl, nullptr, &straight_layout ) );
			make_pipelines( );
		}
		void upload( const std::vector<model_thumbnail::part>& sources, const rig& skeleton, bool weapon )
		{
			for ( const auto& p : sources )
			{
				require( !p.vertices.empty( ) && !p.indices.empty( ) );
				gpu_part gpu;
				gpu.source = &p;
				gpu.skeleton = &skeleton;
				gpu.weapon = weapon;
				struct preview_vertex {
					model_thumbnail::vertex base;
					float arm{ };
				};

				std::vector<float> arms;
				for ( const auto& b : p.bones )
				{
					auto name = canonical( b.name );
					arms.push_back( name.find( "hand" ) != std::string::npos || name.find( "arm_" ) != std::string::npos
										? 1.f
										: 0.f );
				}
				std::vector<preview_vertex> vertices;
				vertices.reserve( p.vertices.size( ) );
				for ( const auto& v : p.vertices )
				{
					preview_vertex value{ v };
					for ( int k = 0; k < 4; k++ )
					{
						if ( v.weights[ k ] > 0 && v.bones[ k ] < arms.size( ) )
						{
							value.arm += v.weights[ k ] * arms[ v.bones[ k ] ];
						}
					}
					vertices.push_back( value );
				}
				gpu.vertices = make_buffer( vertices.size( ) * sizeof( preview_vertex ),
											VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vertices.data( ) );
				gpu.indices = make_buffer( p.indices.size( ) * sizeof( uint32_t ), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
										   p.indices.data( ) );
				gpu.bones = make_buffer( sizeof( XMFLOAT4X4 ) * model_thumbnail::max_skin_bones,
										 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT );
				auto texture = [ & ]( const model_thumbnail::image& img, uint32_t fallback ) {
					const unsigned w = img.w ? img.w : 1, h = img.h ? img.h : 1;
					auto tex = xdraw::create_render_texture(
						w, h, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_FORMAT_R8G8B8A8_UNORM,
						std::bit_width( std::max( w, h ) ), VK_FILTER_LINEAR );
					xdraw::update_texture(
						*tex, img.rgba.empty( ) ? reinterpret_cast<const uint8_t*>( &fallback ) : img.rgba.data( ), w,
						h );
					return tex;
				};
				gpu.textures = { texture( p.color, 0xffd2c3be ), texture( p.normal, 0xffff8080 ),
								 texture( p.ao, 0xffffffff ), texture( p.metalness, 0xff000080 ) };
				VkDescriptorSetAllocateInfo a{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
				a.descriptorPool = descriptors;
				a.descriptorSetCount = 1;
				a.pSetLayouts = &descriptor_layout;
				check( vkAllocateDescriptorSets( device, &a, &gpu.descriptor ) );
				VkDescriptorBufferInfo b{ gpu.bones->handle, 0, VK_WHOLE_SIZE };
				std::array<VkDescriptorImageInfo, 6> images{ };
				std::array<VkWriteDescriptorSet, 7> writes{ };
				for ( unsigned i = 0; i < writes.size( ); i++ )
				{
					auto& w = writes[ i ];
					w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
					w.dstSet = gpu.descriptor;
					w.dstBinding = i;
					w.descriptorCount = 1;
					w.descriptorType =
						i ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
					if ( i )
					{
						images[ i - 1 ] = { sampler, ( i == 6 ? gpu.textures[ 3 ] :
							( i < 4 ? gpu.textures[ i - 1 ] : effects[ i - 4 ] ) )->view,
											VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
						w.pImageInfo = &images[ i - 1 ];
					}
					else
					{
						w.pBufferInfo = &b;
					}
				}
				vkUpdateDescriptorSets( device, writes.size( ), writes.data( ), 0, nullptr );
				parts.push_back( std::move( gpu ) );
			}
		}
		void make_pipelines( )
		{
			VkShaderModule vs = shader( model_preview_vert, sizeof( model_preview_vert ) ), fs{ };
			VkShaderModule cs{ };
			try
			{
				fs = shader( model_preview_frag, sizeof( model_preview_frag ) );
				cs = shader( model_straight_comp, sizeof( model_straight_comp ) );
				std::array<VkPipelineShaderStageCreateInfo, 2> stages{ };
				for ( auto& s : stages )
				{
					s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
					s.pName = "main";
				}
				stages[ 0 ].stage = VK_SHADER_STAGE_VERTEX_BIT;
				stages[ 0 ].module = vs;
				stages[ 1 ].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
				stages[ 1 ].module = fs;
				VkVertexInputBindingDescription binding{ 0, 84, VK_VERTEX_INPUT_RATE_VERTEX };
				std::array<VkVertexInputAttributeDescription, 7> attributes{
					{ { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
					  { 1, 0, VK_FORMAT_R32G32_SFLOAT, 12 },
					  { 2, 0, VK_FORMAT_R32G32B32A32_UINT, 20 },
					  { 3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 36 },
					  { 4, 0, VK_FORMAT_R32G32B32_SFLOAT, 52 },
					  { 5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 64 },
					  { 6, 0, VK_FORMAT_R32_SFLOAT, 80 } }
				};

				VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
				vi.vertexBindingDescriptionCount = 1;
				vi.pVertexBindingDescriptions = &binding;
				vi.vertexAttributeDescriptionCount = attributes.size( );
				vi.pVertexAttributeDescriptions = attributes.data( );
				VkPipelineInputAssemblyStateCreateInfo ia{
					VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO
				};
				ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
				VkViewport viewport{ 0, 0, float( width ), float( height ), 0, 1 };
				VkRect2D scissor{ { 0, 0 }, { width, height } };
				VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
				vp.viewportCount = vp.scissorCount = 1;
				vp.pViewports = &viewport;
				vp.pScissors = &scissor;
				VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
				rs.polygonMode = VK_POLYGON_MODE_FILL;
				rs.cullMode = VK_CULL_MODE_NONE;
				rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
				rs.lineWidth = 1;
				VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
				ms.rasterizationSamples = samples;
				VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
				ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
				ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
				VkPipelineColorBlendAttachmentState blend{ };
				blend.blendEnable = VK_TRUE;
				blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
				blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
				blend.colorBlendOp = VK_BLEND_OP_ADD;
				blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
				blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
				blend.alphaBlendOp = VK_BLEND_OP_ADD;
				blend.colorWriteMask = 15;
				VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
				cb.attachmentCount = 1;
				cb.pAttachments = &blend;
				VkGraphicsPipelineCreateInfo info{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
				info.stageCount = stages.size( );
				info.pStages = stages.data( );
				info.pVertexInputState = &vi;
				info.pInputAssemblyState = &ia;
				info.pViewportState = &vp;
				info.pRasterizationState = &rs;
				info.pMultisampleState = &ms;
				info.pDepthStencilState = &ds;
				info.pColorBlendState = &cb;
				info.layout = layout;
				info.renderPass = pass;
				for ( unsigned additive = 0; additive < 2; additive++ )
				{
					for ( unsigned depth_mode = 0; depth_mode < 3; depth_mode++ )
					{
						blend.dstColorBlendFactor =
							additive ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
						ds.depthTestEnable = depth_mode != 2;
						ds.depthWriteEnable = depth_mode == 0;
						check( vkCreateGraphicsPipelines( device, VK_NULL_HANDLE, 1, &info, nullptr,
														  &pipelines[ additive * 3 + depth_mode ] ) );
					}
				}
				VkComputePipelineCreateInfo compute{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
				compute.layout = straight_layout;
				compute.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
				compute.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
				compute.stage.module = cs;
				compute.stage.pName = "main";
				check( vkCreateComputePipelines( device, VK_NULL_HANDLE, 1, &compute, nullptr, &straight ) );
			}
			catch ( ... )
			{
				if ( cs )
				{
					vkDestroyShaderModule( device, cs, nullptr );
				}
				if ( fs )
				{
					vkDestroyShaderModule( device, fs, nullptr );
				}
				vkDestroyShaderModule( device, vs, nullptr );
				throw;
			}
			vkDestroyShaderModule( device, vs, nullptr );
			vkDestroyShaderModule( device, fs, nullptr );
			vkDestroyShaderModule( device, cs, nullptr );
		}
		void initialize_glow( )
		{
			if ( glow )
			{
				return;
			}
			const auto usage =
				VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
			glow = xdraw::create_render_texture( width, height, usage, VK_FORMAT_R8G8B8A8_UNORM, 1, VK_FILTER_LINEAR );
			glow_temp =
				xdraw::create_render_texture( width, height, usage, VK_FORMAT_R8G8B8A8_UNORM, 1, VK_FILTER_LINEAR );
			VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			view.image = glow->image;
			view.viewType = VK_IMAGE_VIEW_TYPE_2D;
			view.format = VK_FORMAT_R8G8B8A8_UNORM;
			view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			check( vkCreateImageView( device, &view, nullptr, &glow_view ) );
			const std::array<VkImageView, 3> views{ color ? color->view : glow_view, depth->view, glow_view };
			VkFramebufferCreateInfo fb{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
			fb.renderPass = pass;
			fb.attachmentCount = color ? 3 : 2;
			fb.pAttachments = views.data( );
			fb.width = width;
			fb.height = height;
			fb.layers = 1;
			check( vkCreateFramebuffer( device, &fb, nullptr, &glow_framebuffer ) );
			VkDescriptorSetAllocateInfo allocate{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			allocate.descriptorPool = descriptors;
			allocate.descriptorSetCount = 1;
			allocate.pSetLayouts = &straight_descriptor_layout;
			check( vkAllocateDescriptorSets( device, &allocate, &glow_straight ) );
			VkDescriptorImageInfo image{ VK_NULL_HANDLE, glow_view, VK_IMAGE_LAYOUT_GENERAL };
			VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
			write.dstSet = glow_straight;
			write.dstBinding = 0;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
			write.pImageInfo = &image;
			vkUpdateDescriptorSets( device, 1, &write, 0, nullptr );
			std::array<VkDescriptorSetLayoutBinding, 2> bindings{
				{ { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
				  { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr } }
			};
			VkDescriptorSetLayoutCreateInfo dl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
			dl.bindingCount = 2;
			dl.pBindings = bindings.data( );
			check( vkCreateDescriptorSetLayout( device, &dl, nullptr, &bloom_descriptor ) );
			for ( unsigned axis = 0; axis < 2; axis++ )
			{
				allocate.pSetLayouts = &bloom_descriptor;
				check( vkAllocateDescriptorSets( device, &allocate, &bloom_sets[ axis ] ) );
				std::array<VkDescriptorImageInfo, 2> images{
					{ { VK_NULL_HANDLE, axis ? glow_temp->view : glow_view, VK_IMAGE_LAYOUT_GENERAL },
					  { VK_NULL_HANDLE, axis ? glow_view : glow_temp->view, VK_IMAGE_LAYOUT_GENERAL } }
				};
				std::array<VkWriteDescriptorSet, 2> writes{ };
				for ( unsigned i = 0; i < 2; i++ )
				{
					auto& w = writes[ i ];
					w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
					w.dstSet = bloom_sets[ axis ];
					w.dstBinding = i;
					w.descriptorCount = 1;
					w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
					w.pImageInfo = &images[ i ];
				}
				vkUpdateDescriptorSets( device, 2, writes.data( ), 0, nullptr );
			}
			VkPushConstantRange push{ VK_SHADER_STAGE_COMPUTE_BIT, 0, 8 };
			VkPipelineLayoutCreateInfo pl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			pl.setLayoutCount = 1;
			pl.pSetLayouts = &bloom_descriptor;
			pl.pushConstantRangeCount = 1;
			pl.pPushConstantRanges = &push;
			check( vkCreatePipelineLayout( device, &pl, nullptr, &bloom_layout ) );
			auto module = shader( model_bloom_comp, sizeof( model_bloom_comp ) );
			VkComputePipelineCreateInfo info{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
			info.layout = bloom_layout;
			info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
			info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
			info.stage.module = module;
			info.stage.pName = "main";
			const auto result = vkCreateComputePipelines( device, VK_NULL_HANDLE, 1, &info, nullptr, &bloom );
			vkDestroyShaderModule( device, module, nullptr );
			check( result );
		}
		bool has_glow( ) const
		{
			return emits( options.body ) || emits( options.weapon ) || emits( options.arms );
		}
		void prepare( float seconds, bool idle_only )
		{
			prepared_time = seconds;
			if ( has_glow( ) )
			{
				initialize_glow( );
			}
			const auto* sequence = selected_weapon && !viewmodel ? selected_weapon->animation.get( ) : nullptr;
			const auto walk_duration = sequence ? sequence->walk.duration : assets->walk.duration;
			auto time = preview_walk_time( seconds, walk_duration, viewmodel ? 0.f : options.walk_start_fraction, idle_only );
			const viewmodel_clip* vm_clip=nullptr;
			if (viewmodel) {
				const auto action=options.inspect_viewmodel ? viewmodel->inspect : viewmodel->draw;
				if (!idle_only && action && time<action->motion.duration) vm_clip=action.get();
				else { vm_clip=viewmodel->idle.get(); time=std::fmod(std::max(0.f,time-(action ? action->motion.duration : 0.f)),vm_clip->motion.duration); }
			}
			const auto& clip = vm_clip ? vm_clip->motion : sequence ? sequence->animation( time ) : assets->animation( time );
			auto source = clip.sample( assets->character, time );
			posed = model->pose( *assets, source );
			if (viewmodel) for (auto i:model->skeleton.order) {
				const auto found=assets->character.lookup.find(canonical(model->skeleton.names[i]));
				if (found!=assets->character.lookup.end()) {
					auto out=rotation(load(model->skeleton.bind[i]))*XMMatrixInverse(nullptr,rotation(load(assets->character.bind[found->second])))*rotation(load(source[found->second]));
					out.r[3]=load(source[found->second]).r[3]; posed[i]=store(out);
				} else { const auto parent=model->skeleton.parents[i]; const auto local=matrix(model->skeleton.local[i]); posed[i]=store(parent>=0 ? local*load(posed[parent]) : local); }
			}
			attachment = XMMatrixIdentity( );
			draw_weapon = false;
			auto source_hand = assets->character.lookup.find( "hand_r" ),
				 socket = assets->character.lookup.find( "wpn" );
			if ( model->weapon_compatible && model->right_hand >= 0 && source_hand != assets->character.lookup.end( ) &&
				 socket != assets->character.lookup.end( ) )
			{
				auto hand = XMMatrixInverse( nullptr, load( model->driver_corrections[ model->right_hand ] ) ) *
							load( posed[ model->right_hand ] );
				attachment = load( source[ socket->second ] ) *
							 XMMatrixInverse( nullptr, load( source[ source_hand->second ] ) ) * hand;
				draw_weapon = selected_weapon || bool( clip.weapon );
			}
			weapon_pose = assets->weapon.bind;
			if ( selected_weapon && draw_weapon )
			{
				const auto& native_rig = vm_clip ? vm_clip->weapon :
					clip.weapon ? ( std::addressof( clip ) == std::addressof( sequence->walk ) ? sequence->walk_weapon
																							   : sequence->idle_weapon )
								: sequence->walk_weapon;
				auto native_pose = clip.weapon ? clip.weapon->sample( native_rig, time )
								   : sequence && sequence->walk.weapon
									   ? sequence->walk.weapon->sample( native_rig, sequence->walk.duration )
									   : native_rig.bind;
				weapon_pose = selected_weapon->skeleton.bind;
				auto native_root = native_rig.lookup.find( "weapon" );
				auto selected_inverse = selected_weapon->root >= 0
											? XMMatrixInverse( nullptr, load( weapon_pose[ selected_weapon->root ] ) )
											: XMMatrixIdentity( );
				auto native_inverse = native_root != native_rig.lookup.end( )
										  ? XMMatrixInverse( nullptr, load( native_rig.bind[ native_root->second ] ) )
										  : XMMatrixIdentity( );
				auto root_pose = native_root != native_rig.lookup.end( ) ? load( native_pose[ native_root->second ] )
																		 : XMMatrixIdentity( );
				auto pose_inverse = XMMatrixInverse( nullptr, root_pose );
				for ( size_t i = 0; i < weapon_pose.size( ); i++ )
				{
					auto found = native_rig.lookup.find( canonical( selected_weapon->skeleton.names[ i ] ) );
					auto motion =
						found == native_rig.lookup.end( )
							? XMMatrixIdentity( )
							: XMMatrixInverse( nullptr, load( native_rig.bind[ found->second ] ) * native_inverse ) *
								  load( native_pose[ found->second ] ) * pose_inverse;
					weapon_pose[ i ] = store( load( weapon_pose[ i ] ) * selected_inverse * motion * root_pose );
				}
			}
			else if ( draw_weapon )
			{
				weapon_pose = clip.weapon->sample( assets->weapon, time );
			}
			float fx = model->front_x * .9797959f - model->front_y * .2f,
				  fy = model->front_y * .9797959f + model->front_x * .2f;
			float fz = 0.08f;
			if ( std::isfinite( options.orbit_yaw ) && options.orbit_yaw != 0.0f )
			{
				const float c = std::cos( options.orbit_yaw );
				const float s = std::sin( options.orbit_yaw );
				const float rx = fx * c - fy * s;
				const float ry = fx * s + fy * c;
				fx = rx;
				fy = ry;
			}
			if ( std::isfinite( options.orbit_pitch ) && options.orbit_pitch != 0.0f )
			{
				const float pitch = std::clamp( options.orbit_pitch, -1.1f, 1.1f );
				const float cp = std::cos( pitch );
				fx *= cp;
				fy *= cp;
				fz = std::sin( pitch ) * 3.0f;
			}
			const float cam_dist = std::max( model->height, model->view_height ) * 3.0f;
			auto center = XMLoadFloat3( &model->center );
			auto eye = XMVectorAdd(
				center, XMVectorSet( fx * cam_dist, fy * cam_dist, fz * std::max( model->height, model->view_height ), 0 ) );
			auto camera = XMMatrixLookAtRH( eye, center, XMVectorSet( 0, 0, 1, 0 ) ) *
						  XMMatrixOrthographicRH( model->view_height * .75f, model->view_height, 1, cam_dist * 3.0f );
			if (viewmodel) {
				eye=XMVectorSet(0,0,0,1);
				camera=XMMatrixLookAtRH(eye,XMVectorSet(1,0,0,1),XMVectorSet(0,0,1,0))*XMMatrixPerspectiveFovRH(XMConvertToRadians(68.f),.75f,.1f,500.f);
			}
			prepared_camera.camera = store( camera );
			XMStoreFloat4( &prepared_camera.eye, eye );
			projected_bounds = { 1, 1, 0, 0 };
			auto pelvis = model->skeleton.lookup.find( "pelvis" );
			auto origin = pelvis == model->skeleton.lookup.end( )
							  ? XMVectorZero( )
							  : XMVectorSubtract( load( posed[ pelvis->second ] ).r[ 3 ],
												  load( model->skeleton.bind[ pelvis->second ] ).r[ 3 ] );

			auto root = model->skeleton.lookup.find( "root_motion" ), head = model->skeleton.lookup.find( "head_0" );
			const float floor = root == model->skeleton.lookup.end( )
									? 0.f
									: posed[ root->second ]._43 - model->skeleton.bind[ root->second ]._43;
			origin = XMVectorSetZ( origin, floor );
			const float head_shift = head == model->skeleton.lookup.end( )
										 ? 0.f
										 : posed[ head->second ]._43 - model->skeleton.bind[ head->second ]._43 - floor;
			const float hull_height = std::max( 16.f, 72.f + head_shift );
			for ( int i = 0; i < 8; ++i )
			{
				auto point = XMVectorAdd(
					origin, XMVectorSet( i & 1 ? 16.f : -16.f, i & 2 ? 16.f : -16.f, i & 4 ? hull_height : 0.f, 0 ) );
				auto p = XMVector3TransformCoord( point, camera );
				float x = XMVectorGetX( p ) * .5f + .5f, y = .5f - XMVectorGetY( p ) * .5f;
				projected_bounds[ 0 ] = std::min( projected_bounds[ 0 ], x );
				projected_bounds[ 1 ] = std::min( projected_bounds[ 1 ], y );
				projected_bounds[ 2 ] = std::max( projected_bounds[ 2 ], x );
				projected_bounds[ 3 ] = std::max( projected_bounds[ 3 ], y );
			}
			skeleton_lines.clear( );
			for ( auto pair : { std::pair{ "head_0", "neck_0" },
								{ "neck_0", "spine_3" },
								{ "spine_3", "pelvis" },
								{ "spine_3", "arm_upper_L" },
								{ "arm_upper_L", "arm_lower_L" },
								{ "arm_lower_L", "hand_L" },
								{ "spine_3", "arm_upper_R" },
								{ "arm_upper_R", "arm_lower_R" },
								{ "arm_lower_R", "hand_R" },
								{ "pelvis", "leg_upper_L" },
								{ "leg_upper_L", "leg_lower_L" },
								{ "leg_lower_L", "ankle_L" },
								{ "pelvis", "leg_upper_R" },
								{ "leg_upper_R", "leg_lower_R" },
								{ "leg_lower_R", "ankle_R" } } )
			{
				auto a = model->skeleton.lookup.find( canonical( pair.first ) ),
					 b = model->skeleton.lookup.find( canonical( pair.second ) );
				if ( a == model->skeleton.lookup.end( ) || b == model->skeleton.lookup.end( ) )
				{
					continue;
				}
				auto project = [ & ]( size_t bone ) {
					auto p = XMVector3TransformCoord( load( posed[ bone ] ).r[ 3 ], camera );
					return XMFLOAT2{ XMVectorGetX( p ) * .5f + .5f, .5f - XMVectorGetY( p ) * .5f };
				};
				auto p = project( a->second ), q = project( b->second );
				skeleton_lines.push_back( { p.x, p.y, q.x, q.y } );
			}
		}
		void draw( VkCommandBuffer command, bool glow_pass )
		{
			auto push = prepared_camera;
			for ( unsigned weapon_group = 0; weapon_group < 2; weapon_group++ )
			{
				for ( int transparent_pass = 0; transparent_pass < 2; transparent_pass++ )
				{
					for ( auto& p : parts )
					{
						if ( p.weapon != ( weapon_group != 0 ) || ( p.weapon && !draw_weapon ) ||
							 p.source->color.translucent != ( transparent_pass != 0 ) )
						{
							continue;
						}
						VkDeviceSize offset = 0;
						vkCmdBindVertexBuffers( command, 0, 1, &p.vertices->handle, &offset );
						vkCmdBindIndexBuffer( command, p.indices->handle, 0, VK_INDEX_TYPE_UINT32 );
						vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &p.descriptor,
												 0, nullptr );
						const auto& chams = p.weapon ? options.weapon : options.body;
						const auto available = [ & ]( int i ) {
							const auto& layer = chams.layers[ i ];
							return chams.enabled && layer.enabled && layer.material >= 0 && layer.material < 19;
						};
						auto paint = [ & ]( const preview_layer* layer, bool arm = false ) {
							const int mode = layer ? material_mode( layer->material ) : -1;
							// Metallic uses normal alpha blending in the native material.
							const bool additive = mode == 5 || mode == 6 || mode == 7 || mode == 8;
							const unsigned depth_mode = layer && layer->material >= 11					 ? 2
														: p.source->color.translucent || additive || arm ? 1
																										 : 0;
							vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_GRAPHICS,
											   pipelines[ ( additive || glow_pass ? 3 : 0 ) + depth_mode ] );
							push.flags = { p.source->color.cutout		 ? 1.f
										   : p.source->color.translucent ? 0.f
																		 : -1.f,
										   p.source->color.emissive ? 1.f : 0.f,
										   layer ? float( layer->material ) : -1.f, prepared_time };
							push.eye.w = arm ? 1.f : 0.f;
							push.tint = { 1, 1, 1, 1 };
							push.control = { glow_pass ? 1.f : 0.f, p.weapon ? 1.f : std::clamp(options.opacity,0.f,1.f),
								p.source->normal.w && p.source->normal.hemi_octahedral ? 1.f : 0.f,
								p.source->metalness.w && p.source->metalness.hemi_octahedral ? 1.f : 0.f };
							if ( layer )
							{
								push.tint = { layer->color[ 0 ], layer->color[ 1 ], layer->color[ 2 ],
														  layer->color[ 3 ] };
							}
							vkCmdPushConstants( command, layout,
												VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
												sizeof( push ), &push );
							vkCmdDrawIndexed( command, p.source->indices.size( ), 1, 0, 0, 0 );
						};
						// Match the in-game pass order: overlay and electric layers need
						// the original model underneath when no base layer is enabled.
						if ( !( available( 0 ) && chams.layers[ 0 ].material != 7 ) &&
							 !( available( 1 ) && chams.layers[ 1 ].material != 7 ) )
						{
							paint( nullptr );
						}
						if ( chams.enabled )
						{
							for ( auto i : { 1, 0 } )
							{
								if ( available( i ) && chams.layers[i].material != 7 )
								{
									paint( &chams.layers[ i ] );
								}
							}
							for ( auto i : { 1, 0 } ) if ( available( i ) && chams.layers[i].material == 7 ) paint(&chams.layers[i]);
							if (available( 2 )) paint(&chams.layers[2]);
						}
						if ( !p.weapon && options.arms.enabled )
						{
							for ( auto i : { 1, 0, 2 } )
							{
								if ( options.arms.layers[ i ].enabled )
								{
									paint( &options.arms.layers[ i ], true );
								}
							}
						}
					}
				}
			}
		}
		void record( VkCommandBuffer command )
		{

			VkMemoryBarrier reuse{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
			reuse.srcAccessMask = reuse.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
			vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1,
								  &reuse, 0, nullptr, 0, nullptr );
			for ( auto& p : parts )
			{
				if ( p.weapon && !draw_weapon )
				{
					continue;
				}
				auto matrices = model_animation::skin( *p.source, *p.skeleton, p.weapon ? weapon_pose : posed,
													   p.weapon ? attachment : XMMatrixIdentity( ) );
				vkCmdUpdateBuffer( command, p.bones->handle, 0, sizeof( matrices ), matrices.data( ) );
			}
			VkMemoryBarrier palettes{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
			palettes.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			palettes.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1,
								  &palettes, 0, nullptr, 0, nullptr );
			image_barrier( command, output->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0,
						   output->mip_levels );
			std::array<VkClearValue, 3> clear{ };
			clear[ 1 ].depthStencil = { 1, 0 };
			VkRenderPassBeginInfo begin{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
			begin.renderPass = pass;
			begin.framebuffer = framebuffer;
			begin.renderArea.extent = { width, height };
			begin.clearValueCount = color ? 3 : 2;
			begin.pClearValues = clear.data( );
			vkCmdBeginRenderPass( command, &begin, VK_SUBPASS_CONTENTS_INLINE );
			draw( command, false );
			vkCmdEndRenderPass( command );
			if ( has_glow( ) )
			{

				image_barrier( command, glow->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL );
				image_barrier( command, glow_temp->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL );
				VkMemoryBarrier reuse_targets{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
				reuse_targets.srcAccessMask = reuse_targets.dstAccessMask =
					VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
				vkCmdPipelineBarrier( command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
									  0, 1, &reuse_targets, 0, nullptr, 0, nullptr );
				begin.framebuffer = glow_framebuffer;
				vkCmdBeginRenderPass( command, &begin, VK_SUBPASS_CONTENTS_INLINE );
				draw( command, true );
				vkCmdEndRenderPass( command );
				image_barrier( command, glow->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL );
				vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_COMPUTE, straight );
				vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_COMPUTE, straight_layout, 0, 1, &glow_straight,
										 0, nullptr );
				vkCmdDispatch( command, ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
				image_barrier( command, glow->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL );
				vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_COMPUTE, bloom );
				for ( unsigned axis = 0; axis < 2; axis++ )
				{
					const std::array<int, 2> step = axis ? std::array<int, 2>{ 0, 2 } : std::array<int, 2>{ 2, 0 };
					vkCmdPushConstants( command, bloom_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( step ),
										step.data( ) );
					vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_COMPUTE, bloom_layout, 0, 1,
											 &bloom_sets[ axis ], 0, nullptr );
					vkCmdDispatch( command, ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
					image_barrier( command, axis ? glow->image : glow_temp->image, VK_IMAGE_LAYOUT_GENERAL,
								   VK_IMAGE_LAYOUT_GENERAL );
				}
				image_barrier( command, glow->image, VK_IMAGE_LAYOUT_GENERAL,
							   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL );
				glow->uploaded = true;
			}

			image_barrier( command, output->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL );
			vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_COMPUTE, straight );
			vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_COMPUTE, straight_layout, 0, 1,
									 &straight_descriptor, 0, nullptr );
			vkCmdDispatch( command, ( width + 7 ) / 8, ( height + 7 ) / 8, 1 );
			image_barrier( command, output->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL );
			unsigned w = width, h = height;
			for ( unsigned level = 1; level < output->mip_levels; level++ )
			{
				unsigned nw = std::max( 1u, w / 2 ), nh = std::max( 1u, h / 2 );
				image_barrier( command, output->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
							   level );
				VkImageBlit b{ };
				b.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, 1 };
				b.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 };
				b.srcOffsets[ 1 ] = { int( w ), int( h ), 1 };
				b.dstOffsets[ 1 ] = { int( nw ), int( nh ), 1 };
				vkCmdBlitImage( command, output->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, output->image,
								VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR );
				image_barrier( command, output->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, level - 1 );
				image_barrier( command, output->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
							   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, level );
				w = nw;
				h = nh;
			}
			image_barrier( command, output->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
						   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, output->mip_levels - 1 );
			output->uploaded = true;
		}
	};
	animated_scene::animated_scene( std::shared_ptr<const model_animation::actor> m,
									std::shared_ptr<const model_animation::library> a,
									std::shared_ptr<const preview_weapon> w, std::shared_ptr<const viewmodel_sequence> vm )
		: impl_( std::make_unique<implementation>( std::move( m ), std::move( a ), std::move( w ), std::move(vm) ) )
	{
		impl_->initialize( );
	}
	animated_scene::~animated_scene( ) = default;
	std::shared_ptr<xdraw::texture> animated_scene::texture( ) const
	{
		return impl_->output;
	}
	std::shared_ptr<xdraw::texture> animated_scene::glow_texture( ) const
	{
		return impl_->has_glow( ) ? impl_->glow : nullptr;
	}
	void animated_scene::prepare( float time, bool idle, const visual_options& options )
	{
		impl_->options = options;
		impl_->prepare( time, idle );
	}
	const std::array<float, 4>& animated_scene::bounds( ) const
	{
		return impl_->projected_bounds;
	}
	const std::vector<std::array<float, 4>>& animated_scene::skeleton( ) const
	{
		return impl_->skeleton_lines;
	}
	void animated_scene::record( VkCommandBuffer command )
	{
		impl_->record( command );
	}
} // namespace native_preview
