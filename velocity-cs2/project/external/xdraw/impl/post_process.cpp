#include <external/xdraw/post_process.hpp>
#include <external/xdraw/xdraw.hpp>
#include <core/rendering/post_process_spirv.hpp>
#include <core/settings.hpp>
#include <core/features/esp/visuals.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numbers>
#include <stdexcept>

namespace xdraw {
	namespace {
		constexpr unsigned k_bloom_passes = 7;
		// 0=src, 1=bloom0(1/2), 2=bloom1(1/4), 3=bloom2(1/8), 4=bloom3(1/16)
		constexpr std::array<unsigned, k_bloom_passes> k_bloom_src{ 0, 1, 2, 3, 4, 3, 2 };
		constexpr std::array<unsigned, k_bloom_passes> k_bloom_dst{ 1, 2, 3, 4, 3, 2, 1 };

		struct alignas( 16 ) post_uniforms {
			float screen_info[ 4 ]{ };   // 1/w, 1/h, time_sec, swap_rb
			float flags_a[ 4 ]{ };       // mblur, ca, bloom, sharpen
			float flags_b[ 4 ]{ };       // color_grade, vignette, grain, lens_crt
			float flags_c[ 4 ]{ };       // bars, preset_id, preset_strength, ca_mode
			float mblur_dir[ 4 ]{ };     // dir_x, dir_y, radial_fwd, samples
			float mblur_cfg[ 4 ]{ };     // center_safe, ca_motion_boost, motion_mag, unused
			float ca_cfg[ 4 ]{ };        // intensity, edge_falloff, unused, unused
			float bloom_cfg[ 4 ]{ };     // r, g, b, intensity
			float sharpen_cfg[ 4 ]{ };   // sharpen_strength, clarity, unused, unused
			float color_a[ 4 ]{ };       // exposure, contrast, saturation, vibrance
			float color_b[ 4 ]{ };       // temperature, tint_gm, shadows, highlights
			float color_c[ 4 ]{ };       // gamma, filter_intensity, preserve_luma, unused
			float color_filter[ 4 ]{ };  // r, g, b, 1
			float vig_cfg[ 4 ]{ };       // r, g, b, strength
			float vig_shape[ 4 ]{ };     // radius, softness, bars_height, bars_softness
			float film_cfg[ 4 ]{ };      // grain_intensity, grain_size, grain_colored, lens_distort
			float crt_cfg[ 4 ]{ };       // scanline_intensity, scanline_density, unused, unused
			float flags_d[ 4 ]{ };       // rain_droplets, god_rays, thermal, psychedelic
			float rain_cfg[ 4 ]{ };      // intensity, scale, speed, unused
			float rays_cfg[ 4 ]{ };      // r, g, b, intensity
			float rays_pos[ 4 ]{ };      // sun_x, sun_y, decay, thermal_contrast
			float psych_cfg[ 4 ]{ };     // swirl, wave, kaleidoscope, hue_shift
			float shock_cfg[ 4 ]{ };     // progress, strength, desaturate, thermal_intensity
			float shock_col[ 4 ]{ };     // r, g, b, 1
		};
		static_assert( sizeof( post_uniforms ) == 24 * 16 );

		std::atomic<std::int64_t> g_shockwave_start_ns{ 0 };

		struct bloom_push {
			float texel_x;
			float texel_y;
			float threshold;
			float soft_knee;
			std::uint32_t mode;
		};

		struct post_state {
			VkDevice device{ };
			VkExtent2D extent{ };
			bool bgr_target{ false };
			bool bloom_initialized{ false };

			std::shared_ptr<texture> src;
			std::shared_ptr<texture> dst;
			std::array<std::shared_ptr<texture>, 4> bloom;

			VkBuffer ubo_buffer{ };
			VkDeviceMemory ubo_memory{ };
			void* ubo_mapped{ };

			VkDescriptorPool pool{ };
			VkDescriptorSetLayout bloom_set_layout{ };
			VkPipelineLayout bloom_pipe_layout{ };
			VkShaderModule bloom_shader{ };
			VkPipeline bloom_pipeline{ };
			std::array<VkDescriptorSet, k_bloom_passes> bloom_sets{ };

			VkDescriptorSetLayout compose_set_layout{ };
			VkPipelineLayout compose_pipe_layout{ };
			VkShaderModule compose_shader{ };
			VkPipeline compose_pipeline{ };
			VkDescriptorSet compose_set{ };
		} pp;

		struct motion_tracker {
			math::vector3 prev_angles{ };
			math::vector3 prev_origin{ };
			bool valid{ false };
			float smooth_vx{ 0.0f };
			float smooth_vy{ 0.0f };
			float smooth_fwd{ 0.0f };
			float smooth_mag{ 0.0f };
			float elapsed_time{ 0.0f };
		} motion;

		void check_vk( VkResult r )
		{
			if ( r != VK_SUCCESS )
			{
				throw std::runtime_error( "Vulkan post-process error " + std::to_string( r ) );
			}
		}

		std::uint32_t find_host_memory_type( std::uint32_t type_bits )
		{
			const auto ctx = current_renderer( );
			const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
			for ( std::uint32_t i = 0; i < ctx.memory.memoryTypeCount; ++i )
			{
				if ( ( type_bits & ( 1u << i ) ) && ( ctx.memory.memoryTypes[ i ].propertyFlags & want ) == want )
				{
					return i;
				}
			}
			throw std::runtime_error( "No host-visible Vulkan memory for post-process UBO" );
		}

		void transition( VkCommandBuffer cmd, VkImage img, VkImageLayout old_l, VkImageLayout new_l,
						 VkAccessFlags src_acc, VkAccessFlags dst_acc, VkPipelineStageFlags src_st,
						 VkPipelineStageFlags dst_st )
		{
			VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
			b.srcAccessMask = src_acc;
			b.dstAccessMask = dst_acc;
			b.oldLayout = old_l;
			b.newLayout = new_l;
			b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.image = img;
			b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdPipelineBarrier( cmd, src_st, dst_st, 0, 0, nullptr, 0, nullptr, 1, &b );
		}

		bool rain_droplets_active( )
		{
			const auto& cfg = settings::g_misc.m_post_process;
			if ( cfg.rain_droplets.enabled.value ) return true;
			if ( cfg.rain_droplets.auto_with_rain.value && settings::g_world.m_weather.enabled.value &&
				 settings::g_world.m_weather.type.value == settings::world::weather::weather_type::rain )
			{
				return true;
			}
			return false;
		}

		float current_shockwave_progress( )
		{
			const auto& cfg = settings::g_misc.m_post_process.kill_shockwave;
			if ( !cfg.enabled.value ) return 0.0f;
			const auto start_ns = g_shockwave_start_ns.load( std::memory_order_acquire );
			if ( start_ns <= 0 ) return 0.0f;
			const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
									std::chrono::steady_clock::now( ).time_since_epoch( ) )
									.count( );
			const float elapsed = static_cast<float>( now_ns - start_ns ) * 1e-9f;
			const float dur = std::clamp( cfg.duration.value, 0.15f, 2.0f );
			if ( elapsed <= 0.0f || elapsed >= dur ) return 0.0f;
			return elapsed / dur;
		}

		bool any_effect_active( )
		{
			const auto& cfg = settings::g_misc.m_post_process;
			return cfg.motion_blur.enabled.value || cfg.m_chromatic_aberration.enabled.value ||
				   cfg.gpu_bloom.enabled.value || cfg.sharpen.enabled.value || cfg.color_grading.enabled.value ||
				   ( cfg.style_preset.value > 0 && cfg.preset_strength.value > 0.005f ) ||
				   cfg.vignette.enabled.value || cfg.film_grain.enabled.value || cfg.lens_crt.enabled.value ||
				   cfg.cinematic_bars.enabled.value || rain_droplets_active( ) || cfg.god_rays.enabled.value ||
				   cfg.thermal.enabled.value || cfg.psychedelic.enabled.value || current_shockwave_progress( ) > 0.001f;
		}
	} // namespace

	void initialize_post_process( VkDevice device, VkExtent2D extent, VkFormat format )
	{
		shutdown_post_process( );
		if ( !device || extent.width < 16 || extent.height < 16 )
		{
			return;
		}
		pp.device = device;
		pp.extent = extent;
		pp.bgr_target = ( format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB );
		pp.bloom_initialized = false;

		try
		{
			pp.src = create_render_texture(
				int( extent.width ), int( extent.height ),
				VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
				pp.bgr_target ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R8G8B8A8_UNORM, 1, VK_FILTER_LINEAR );

			pp.dst = create_render_texture(
				int( extent.width ), int( extent.height ),
				VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
				VK_FORMAT_R8G8B8A8_UNORM, 1, VK_FILTER_NEAREST );

			unsigned bw = extent.width, bh = extent.height;
			for ( unsigned i = 0; i < 4; ++i )
			{
				bw = std::max( 1u, bw / 2 );
				bh = std::max( 1u, bh / 2 );
				pp.bloom[ i ] = create_render_texture(
					int( bw ), int( bh ),
					VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
					VK_FORMAT_R8G8B8A8_UNORM, 1, VK_FILTER_LINEAR );
			}

			// Uniform buffer for compose shader parameters
			VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
			bi.size = sizeof( post_uniforms );
			bi.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
			check_vk( vkCreateBuffer( device, &bi, nullptr, &pp.ubo_buffer ) );

			VkMemoryRequirements req{ };
			vkGetBufferMemoryRequirements( device, pp.ubo_buffer, &req );
			VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
			ai.allocationSize = req.size;
			ai.memoryTypeIndex = find_host_memory_type( req.memoryTypeBits );
			check_vk( vkAllocateMemory( device, &ai, nullptr, &pp.ubo_memory ) );
			check_vk( vkBindBufferMemory( device, pp.ubo_buffer, pp.ubo_memory, 0 ) );
			check_vk( vkMapMemory( device, pp.ubo_memory, 0, sizeof( post_uniforms ), 0, &pp.ubo_mapped ) );
			std::memset( pp.ubo_mapped, 0, sizeof( post_uniforms ) );

			// Descriptor set layouts
			{
				std::array<VkDescriptorSetLayoutBinding, 2> bindings{
					VkDescriptorSetLayoutBinding{ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
					VkDescriptorSetLayoutBinding{ 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
				};
				VkDescriptorSetLayoutCreateInfo ci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
				ci.bindingCount = static_cast<std::uint32_t>( bindings.size( ) );
				ci.pBindings = bindings.data( );
				check_vk( vkCreateDescriptorSetLayout( device, &ci, nullptr, &pp.bloom_set_layout ) );
			}
			{
				std::array<VkDescriptorSetLayoutBinding, 4> bindings{
					VkDescriptorSetLayoutBinding{ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
					VkDescriptorSetLayoutBinding{ 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
					VkDescriptorSetLayoutBinding{ 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
					VkDescriptorSetLayoutBinding{ 3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
				};
				VkDescriptorSetLayoutCreateInfo ci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
				ci.bindingCount = static_cast<std::uint32_t>( bindings.size( ) );
				ci.pBindings = bindings.data( );
				check_vk( vkCreateDescriptorSetLayout( device, &ci, nullptr, &pp.compose_set_layout ) );
			}

			// Descriptor pool
			std::array<VkDescriptorPoolSize, 3> pool_sizes{ {
				{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, k_bloom_passes + 2 },
				{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, k_bloom_passes + 1 },
				{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1 }
			} };
			VkDescriptorPoolCreateInfo pool_ci{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
			pool_ci.maxSets = k_bloom_passes + 1;
			pool_ci.poolSizeCount = static_cast<std::uint32_t>( pool_sizes.size( ) );
			pool_ci.pPoolSizes = pool_sizes.data( );
			check_vk( vkCreateDescriptorPool( device, &pool_ci, nullptr, &pp.pool ) );

			// Allocate & bind bloom descriptor sets
			std::array<VkDescriptorSetLayout, k_bloom_passes> b_layouts{ };
			b_layouts.fill( pp.bloom_set_layout );
			VkDescriptorSetAllocateInfo alloc_b{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			alloc_b.descriptorPool = pp.pool;
			alloc_b.descriptorSetCount = k_bloom_passes;
			alloc_b.pSetLayouts = b_layouts.data( );
			check_vk( vkAllocateDescriptorSets( device, &alloc_b, pp.bloom_sets.data( ) ) );

			auto get_level = []( unsigned idx ) -> const texture& {
				return idx == 0 ? *pp.src : *pp.bloom[ idx - 1 ];
			};
			for ( unsigned i = 0; i < k_bloom_passes; ++i )
			{
				const auto& in_tex = get_level( k_bloom_src[ i ] );
				const auto& out_tex = get_level( k_bloom_dst[ i ] );
				VkDescriptorImageInfo in_info{ in_tex.sampler, in_tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
				VkDescriptorImageInfo out_info{ VK_NULL_HANDLE, out_tex.view, VK_IMAGE_LAYOUT_GENERAL };
				std::array<VkWriteDescriptorSet, 2> w{ };
				w[ 0 ].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
				w[ 0 ].dstSet = pp.bloom_sets[ i ];
				w[ 0 ].dstBinding = 0;
				w[ 0 ].descriptorCount = 1;
				w[ 0 ].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
				w[ 0 ].pImageInfo = &in_info;
				w[ 1 ].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
				w[ 1 ].dstSet = pp.bloom_sets[ i ];
				w[ 1 ].dstBinding = 1;
				w[ 1 ].descriptorCount = 1;
				w[ 1 ].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
				w[ 1 ].pImageInfo = &out_info;
				vkUpdateDescriptorSets( device, 2, w.data( ), 0, nullptr );
			}

			// Allocate & bind compose descriptor set
			VkDescriptorSetAllocateInfo alloc_c{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
			alloc_c.descriptorPool = pp.pool;
			alloc_c.descriptorSetCount = 1;
			alloc_c.pSetLayouts = &pp.compose_set_layout;
			check_vk( vkAllocateDescriptorSets( device, &alloc_c, &pp.compose_set ) );

			VkDescriptorImageInfo src_info{ pp.src->sampler, pp.src->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
			VkDescriptorImageInfo bloom_info{ pp.bloom[ 0 ]->sampler, pp.bloom[ 0 ]->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
			VkDescriptorImageInfo dst_info{ VK_NULL_HANDLE, pp.dst->view, VK_IMAGE_LAYOUT_GENERAL };
			VkDescriptorBufferInfo ubo_info{ pp.ubo_buffer, 0, sizeof( post_uniforms ) };
			std::array<VkWriteDescriptorSet, 4> wc{ };
			wc[ 0 ] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, pp.compose_set, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &src_info, nullptr, nullptr };
			wc[ 1 ] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, pp.compose_set, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &bloom_info, nullptr, nullptr };
			wc[ 2 ] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, pp.compose_set, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dst_info, nullptr, nullptr };
			wc[ 3 ] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, pp.compose_set, 3, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &ubo_info, nullptr };
			vkUpdateDescriptorSets( device, 4, wc.data( ), 0, nullptr );

			// Bloom pipeline
			VkPushConstantRange b_push{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( bloom_push ) };
			VkPipelineLayoutCreateInfo b_layout{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			b_layout.setLayoutCount = 1;
			b_layout.pSetLayouts = &pp.bloom_set_layout;
			b_layout.pushConstantRangeCount = 1;
			b_layout.pPushConstantRanges = &b_push;
			check_vk( vkCreatePipelineLayout( device, &b_layout, nullptr, &pp.bloom_pipe_layout ) );

			VkShaderModuleCreateInfo b_sm{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
			b_sm.codeSize = sizeof( post_bloom_shader );
			b_sm.pCode = post_bloom_shader;
			check_vk( vkCreateShaderModule( device, &b_sm, nullptr, &pp.bloom_shader ) );

			VkComputePipelineCreateInfo b_pipe{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
			b_pipe.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, pp.bloom_shader, "main", nullptr };
			b_pipe.layout = pp.bloom_pipe_layout;
			check_vk( vkCreateComputePipelines( device, VK_NULL_HANDLE, 1, &b_pipe, nullptr, &pp.bloom_pipeline ) );

			// Compose pipeline
			VkPipelineLayoutCreateInfo c_layout{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
			c_layout.setLayoutCount = 1;
			c_layout.pSetLayouts = &pp.compose_set_layout;
			check_vk( vkCreatePipelineLayout( device, &c_layout, nullptr, &pp.compose_pipe_layout ) );

			VkShaderModuleCreateInfo c_sm{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
			c_sm.codeSize = sizeof( post_compose_shader );
			c_sm.pCode = post_compose_shader;
			check_vk( vkCreateShaderModule( device, &c_sm, nullptr, &pp.compose_shader ) );

			VkComputePipelineCreateInfo c_pipe{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
			c_pipe.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, pp.compose_shader, "main", nullptr };
			c_pipe.layout = pp.compose_pipe_layout;
			check_vk( vkCreateComputePipelines( device, VK_NULL_HANDLE, 1, &c_pipe, nullptr, &pp.compose_pipeline ) );
		}
		catch ( ... )
		{
			shutdown_post_process( );
			throw;
		}
	}

	void shutdown_post_process( )
	{
		if ( !pp.device )
		{
			return;
		}
		const auto device = pp.device;
		if ( pp.compose_pipeline ) vkDestroyPipeline( device, pp.compose_pipeline, nullptr );
		if ( pp.compose_shader ) vkDestroyShaderModule( device, pp.compose_shader, nullptr );
		if ( pp.compose_pipe_layout ) vkDestroyPipelineLayout( device, pp.compose_pipe_layout, nullptr );
		if ( pp.bloom_pipeline ) vkDestroyPipeline( device, pp.bloom_pipeline, nullptr );
		if ( pp.bloom_shader ) vkDestroyShaderModule( device, pp.bloom_shader, nullptr );
		if ( pp.bloom_pipe_layout ) vkDestroyPipelineLayout( device, pp.bloom_pipe_layout, nullptr );
		if ( pp.pool ) vkDestroyDescriptorPool( device, pp.pool, nullptr );
		if ( pp.compose_set_layout ) vkDestroyDescriptorSetLayout( device, pp.compose_set_layout, nullptr );
		if ( pp.bloom_set_layout ) vkDestroyDescriptorSetLayout( device, pp.bloom_set_layout, nullptr );
		if ( pp.ubo_mapped && pp.ubo_memory ) vkUnmapMemory( device, pp.ubo_memory );
		if ( pp.ubo_buffer ) vkDestroyBuffer( device, pp.ubo_buffer, nullptr );
		if ( pp.ubo_memory ) vkFreeMemory( device, pp.ubo_memory, nullptr );
		pp.src.reset( );
		pp.dst.reset( );
		pp.bloom = { };
		pp = { };
		motion = { };
	}

	bool post_process_ready( )
	{
		return pp.compose_pipeline != VK_NULL_HANDLE && pp.bloom_pipeline != VK_NULL_HANDLE;
	}

	bool post_process_active( )
	{
		return any_effect_active( );
	}

	void trigger_kill_shockwave( )
	{
		if ( !settings::g_misc.m_post_process.kill_shockwave.enabled.value ) return;
		const auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
								std::chrono::steady_clock::now( ).time_since_epoch( ) )
								.count( );
		g_shockwave_start_ns.store( now_ns, std::memory_order_release );
	}

	void record_post_process( VkCommandBuffer command, VkImage image, VkExtent2D extent, VkImageLayout layout )
	{
		if ( !post_process_ready( ) || !image || extent.width != pp.extent.width || extent.height != pp.extent.height )
		{
			return;
		}
		if ( !any_effect_active( ) )
		{
			motion.valid = false;
			motion.smooth_vx = motion.smooth_vy = motion.smooth_fwd = motion.smooth_mag = 0.0f;
			return;
		}

		const auto& cfg = settings::g_misc.m_post_process;
		const float dt = std::clamp( xdraw::delta_time( ), 0.0005f, 0.05f );
		motion.elapsed_time += dt;

		// Compute camera turn velocity + forward movement speed for motion blur & dynamic CA
		float target_vx = 0.0f;
		float target_vy = 0.0f;
		float target_fwd = 0.0f;
		if ( ( cfg.motion_blur.enabled.value || ( cfg.m_chromatic_aberration.enabled.value && cfg.m_chromatic_aberration.motion_boost.value > 0.01f ) ) &&
			 velocity::game::visual_camera.valid )
		{
			const auto cur_ang = velocity::game::visual_camera.angles;
			const auto cur_org = velocity::game::visual_camera.origin;
			if ( motion.valid )
			{
				const float dy = std::remainder( cur_ang.y - motion.prev_angles.y, 360.0f );
				const float dp = cur_ang.x - motion.prev_angles.x;
				const float ang_speed = std::hypot( dy, dp ) / dt;
				const float thresh = std::clamp( cfg.motion_blur.falling_min.value, 0.0f, 40.0f ) * 6.0f;

				if ( ang_speed > thresh && ang_speed < 6000.0f )
				{
					const float excess = ( ang_speed - thresh ) / std::max( ang_speed, 1.0f );
					const float scale = std::clamp( cfg.motion_blur.strength.value, 0.05f, 3.0f ) *
										std::clamp( cfg.motion_blur.rotation_scale.value, 0.1f, 3.0f );
					// Normalized UV shift per 1/60s shutter interval
					target_vx = ( -dy / dt ) * ( 1.0f / ( 90.0f * 60.0f ) ) * excess * scale;
					target_vy = ( dp / dt ) * ( 1.0f / ( 55.0f * 60.0f ) ) * excess * scale;
				}

				const auto delta_pos = cur_org - motion.prev_origin;
				const float move_dist = delta_pos.length( );
				if ( move_dist < 180.0f )
				{
					const float pitch_r = cur_ang.x * ( std::numbers::pi_v<float> / 180.0f );
					const float yaw_r = cur_ang.y * ( std::numbers::pi_v<float> / 180.0f );
					const math::vector3 fwd{
						std::cos( pitch_r ) * std::cos( yaw_r ),
						std::cos( pitch_r ) * std::sin( yaw_r ),
						-std::sin( pitch_r )
					};
					const float fwd_speed = std::abs( delta_pos.x * fwd.x + delta_pos.y * fwd.y + delta_pos.z * fwd.z ) / dt;
					if ( fwd_speed > 120.0f )
					{
						const float norm = std::clamp( ( fwd_speed - 120.0f ) / 320.0f, 0.0f, 1.5f );
						target_fwd = norm * 0.055f * std::clamp( cfg.motion_blur.forward_blur.value, 0.0f, 2.0f ) *
									 std::clamp( cfg.motion_blur.strength.value, 0.05f, 3.0f );
					}
				}
			}
			motion.prev_angles = cur_ang;
			motion.prev_origin = cur_org;
			motion.valid = true;
		}
		else
		{
			motion.valid = false;
		}

		const float rise = std::clamp( dt * 22.0f, 0.12f, 1.0f );
		const float decay = std::clamp( dt * 11.0f, 0.06f, 1.0f );
		const auto smooth_step = [&]( float cur, float tgt ) {
			const float a = std::abs( tgt ) > std::abs( cur ) ? rise : decay;
			return cur + ( tgt - cur ) * a;
		};
		motion.smooth_vx = smooth_step( motion.smooth_vx, target_vx );
		motion.smooth_vy = smooth_step( motion.smooth_vy, target_vy );
		motion.smooth_fwd = smooth_step( motion.smooth_fwd, target_fwd );
		motion.smooth_mag = std::clamp( std::hypot( motion.smooth_vx, motion.smooth_vy ) * 16.0f + motion.smooth_fwd * 12.0f, 0.0f, 1.5f );

		// Fill UBO
		post_uniforms u{ };
		u.screen_info[ 0 ] = 1.0f / static_cast<float>( extent.width );
		u.screen_info[ 1 ] = 1.0f / static_cast<float>( extent.height );
		u.screen_info[ 2 ] = motion.elapsed_time;
		u.screen_info[ 3 ] = pp.bgr_target ? 1.0f : 0.0f;

		u.flags_a[ 0 ] = cfg.motion_blur.enabled.value ? 1.0f : 0.0f;
		u.flags_a[ 1 ] = cfg.m_chromatic_aberration.enabled.value ? 1.0f : 0.0f;
		u.flags_a[ 2 ] = cfg.gpu_bloom.enabled.value ? 1.0f : 0.0f;
		u.flags_a[ 3 ] = cfg.sharpen.enabled.value ? 1.0f : 0.0f;

		u.flags_b[ 0 ] = cfg.color_grading.enabled.value ? 1.0f : 0.0f;
		u.flags_b[ 1 ] = cfg.vignette.enabled.value ? 1.0f : 0.0f;
		u.flags_b[ 2 ] = cfg.film_grain.enabled.value ? 1.0f : 0.0f;
		u.flags_b[ 3 ] = cfg.lens_crt.enabled.value ? 1.0f : 0.0f;

		u.flags_c[ 0 ] = cfg.cinematic_bars.enabled.value ? 1.0f : 0.0f;
		u.flags_c[ 1 ] = static_cast<float>( std::clamp( cfg.style_preset.value, 0, 9 ) );
		u.flags_c[ 2 ] = std::clamp( cfg.preset_strength.value, 0.0f, 1.0f );
		u.flags_c[ 3 ] = static_cast<float>( std::clamp( cfg.m_chromatic_aberration.mode.value, 0, 2 ) );

		u.mblur_dir[ 0 ] = std::clamp( motion.smooth_vx, -0.14f, 0.14f );
		u.mblur_dir[ 1 ] = std::clamp( motion.smooth_vy, -0.14f, 0.14f );
		u.mblur_dir[ 2 ] = std::clamp( motion.smooth_fwd, 0.0f, 0.12f );
		u.mblur_dir[ 3 ] = static_cast<float>( std::clamp( cfg.motion_blur.samples.value, 4, 24 ) );

		u.mblur_cfg[ 0 ] = std::clamp( cfg.motion_blur.center_safe.value, 0.0f, 1.0f );
		u.mblur_cfg[ 1 ] = std::clamp( cfg.m_chromatic_aberration.motion_boost.value, 0.0f, 2.0f );
		u.mblur_cfg[ 2 ] = motion.smooth_mag;

		u.ca_cfg[ 0 ] = std::clamp( cfg.m_chromatic_aberration.intensity.value, 0.0f, 0.05f );
		u.ca_cfg[ 1 ] = std::clamp( cfg.m_chromatic_aberration.edge_falloff.value, 0.2f, 3.0f );

		u.bloom_cfg[ 0 ] = cfg.gpu_bloom.tint.value.r / 255.0f;
		u.bloom_cfg[ 1 ] = cfg.gpu_bloom.tint.value.g / 255.0f;
		u.bloom_cfg[ 2 ] = cfg.gpu_bloom.tint.value.b / 255.0f;
		u.bloom_cfg[ 3 ] = std::clamp( cfg.gpu_bloom.intensity.value, 0.0f, 2.5f );

		u.sharpen_cfg[ 0 ] = std::clamp( cfg.sharpen.strength.value, 0.0f, 1.5f );
		u.sharpen_cfg[ 1 ] = std::clamp( cfg.sharpen.clarity.value, 0.0f, 1.0f );

		u.color_a[ 0 ] = std::clamp( cfg.color_grading.exposure.value, -2.0f, 2.0f );
		u.color_a[ 1 ] = std::clamp( cfg.color_grading.contrast.value, 0.4f, 2.0f );
		u.color_a[ 2 ] = std::clamp( cfg.color_grading.saturation.value, 0.0f, 2.5f );
		u.color_a[ 3 ] = std::clamp( cfg.color_grading.vibrance.value, -1.0f, 1.5f );

		u.color_b[ 0 ] = std::clamp( cfg.color_grading.temperature.value, -1.0f, 1.0f );
		u.color_b[ 1 ] = std::clamp( cfg.color_grading.tint_gm.value, -1.0f, 1.0f );
		u.color_b[ 2 ] = std::clamp( cfg.color_grading.shadows.value, -1.0f, 1.0f );
		u.color_b[ 3 ] = std::clamp( cfg.color_grading.highlights.value, -1.0f, 1.0f );

		u.color_c[ 0 ] = std::clamp( cfg.color_grading.gamma.value, 0.4f, 2.5f );
		u.color_c[ 1 ] = std::clamp( cfg.color_grading.intensity.value, 0.0f, 0.85f );
		u.color_c[ 2 ] = cfg.color_grading.preserve_luma.value ? 1.0f : 0.0f;

		u.color_filter[ 0 ] = cfg.color_grading.tint.value.r / 255.0f;
		u.color_filter[ 1 ] = cfg.color_grading.tint.value.g / 255.0f;
		u.color_filter[ 2 ] = cfg.color_grading.tint.value.b / 255.0f;
		u.color_filter[ 3 ] = 1.0f;

		u.vig_cfg[ 0 ] = cfg.vignette.color.value.r / 255.0f;
		u.vig_cfg[ 1 ] = cfg.vignette.color.value.g / 255.0f;
		u.vig_cfg[ 2 ] = cfg.vignette.color.value.b / 255.0f;
		u.vig_cfg[ 3 ] = std::clamp( cfg.vignette.strength.value, 0.0f, 1.5f );

		u.vig_shape[ 0 ] = std::clamp( cfg.vignette.size.value, 0.15f, 1.15f );
		u.vig_shape[ 1 ] = std::clamp( cfg.vignette.softness.value, 0.05f, 0.95f );
		u.vig_shape[ 2 ] = std::clamp( cfg.cinematic_bars.height.value, 0.01f, 0.22f );
		u.vig_shape[ 3 ] = std::clamp( cfg.cinematic_bars.softness.value, 0.0f, 0.03f );

		u.film_cfg[ 0 ] = std::clamp( cfg.film_grain.intensity.value, 0.0f, 0.35f );
		u.film_cfg[ 1 ] = std::clamp( cfg.film_grain.size.value, 1.0f, 4.0f );
		u.film_cfg[ 2 ] = cfg.film_grain.colored.value ? 1.0f : 0.0f;
		u.film_cfg[ 3 ] = std::clamp( cfg.lens_crt.distortion.value, -0.35f, 0.35f );

		u.crt_cfg[ 0 ] = std::clamp( cfg.lens_crt.scanlines.value, 0.0f, 0.6f );
		u.crt_cfg[ 1 ] = std::clamp( cfg.lens_crt.scanline_density.value, 0.5f, 3.0f );

		u.flags_d[ 0 ] = rain_droplets_active( ) ? 1.0f : 0.0f;
		u.flags_d[ 1 ] = cfg.god_rays.enabled.value ? 1.0f : 0.0f;
		u.flags_d[ 2 ] = cfg.thermal.enabled.value ? 1.0f : 0.0f;
		u.flags_d[ 3 ] = cfg.psychedelic.enabled.value ? 1.0f : 0.0f;

		u.rain_cfg[ 0 ] = std::clamp( cfg.rain_droplets.intensity.value, 0.0f, 2.0f );
		u.rain_cfg[ 1 ] = std::clamp( cfg.rain_droplets.scale.value, 0.4f, 2.5f );
		u.rain_cfg[ 2 ] = std::clamp( cfg.rain_droplets.speed.value, 0.2f, 3.0f );

		u.rays_cfg[ 0 ] = cfg.god_rays.tint.value.r / 255.0f;
		u.rays_cfg[ 1 ] = cfg.god_rays.tint.value.g / 255.0f;
		u.rays_cfg[ 2 ] = cfg.god_rays.tint.value.b / 255.0f;
		u.rays_cfg[ 3 ] = std::clamp( cfg.god_rays.intensity.value, 0.0f, 2.0f );

		u.rays_pos[ 0 ] = std::clamp( cfg.god_rays.sun_x.value, 0.0f, 1.0f );
		u.rays_pos[ 1 ] = std::clamp( cfg.god_rays.sun_y.value, 0.0f, 0.8f );
		u.rays_pos[ 2 ] = std::clamp( cfg.god_rays.decay.value, 0.80f, 0.99f );
		u.rays_pos[ 3 ] = std::clamp( cfg.thermal.contrast.value, 0.5f, 2.5f );

		u.psych_cfg[ 0 ] = std::clamp( cfg.psychedelic.swirl.value, 0.0f, 1.5f );
		u.psych_cfg[ 1 ] = std::clamp( cfg.psychedelic.wave.value, 0.0f, 1.5f );
		u.psych_cfg[ 2 ] = std::clamp( cfg.psychedelic.kaleidoscope.value, 0.0f, 1.0f );
		u.psych_cfg[ 3 ] = std::clamp( cfg.psychedelic.hue_shift.value, 0.0f, 2.0f );

		u.shock_cfg[ 0 ] = current_shockwave_progress( );
		u.shock_cfg[ 1 ] = std::clamp( cfg.kill_shockwave.strength.value, 0.1f, 2.5f );
		u.shock_cfg[ 2 ] = cfg.kill_shockwave.desaturate.value ? 1.0f : 0.0f;
		u.shock_cfg[ 3 ] = std::clamp( cfg.thermal.intensity.value, 0.0f, 1.0f );

		u.shock_col[ 0 ] = cfg.kill_shockwave.ring_color.value.r / 255.0f;
		u.shock_col[ 1 ] = cfg.kill_shockwave.ring_color.value.g / 255.0f;
		u.shock_col[ 2 ] = cfg.kill_shockwave.ring_color.value.b / 255.0f;
		u.shock_col[ 3 ] = 1.0f;

		std::memcpy( pp.ubo_mapped, &u, sizeof( u ) );

		// 1. Copy current game framebuffer -> pp.src
		transition( command, image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
					VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		transition( command, pp.src->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					0, VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );

		VkImageCopy copy{ };
		copy.srcSubresource = copy.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		copy.extent = { extent.width, extent.height, 1 };
		vkCmdCopyImage( command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pp.src->image,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );

		transition( command, pp.src->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
					VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );

		// 2. Optional multi-pass GPU bloom pyramid
		if ( cfg.gpu_bloom.enabled.value && cfg.gpu_bloom.intensity.value > 0.005f )
		{
			vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_COMPUTE, pp.bloom_pipeline );
			const float rad = std::clamp( cfg.gpu_bloom.radius.value, 0.5f, 3.0f );
			const float thresh = std::clamp( cfg.gpu_bloom.threshold.value, 0.05f, 1.4f );
			const float knee = std::clamp( cfg.gpu_bloom.soft_knee.value, 0.05f, 0.8f );

			std::array<bool, 5> written{ };
			written[ 0 ] = true;
			auto get_level = []( unsigned idx ) -> const texture& {
				return idx == 0 ? *pp.src : *pp.bloom[ idx - 1 ];
			};

			for ( unsigned i = 0; i < k_bloom_passes; ++i )
			{
				const auto& in_t = get_level( k_bloom_src[ i ] );
				const auto& out_t = get_level( k_bloom_dst[ i ] );
				const bool reused = written[ k_bloom_dst[ i ] ];
				transition( command, out_t.image,
							reused ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
							VK_IMAGE_LAYOUT_GENERAL,
							reused ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_SHADER_WRITE_BIT,
							reused ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
							VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );

				vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_COMPUTE, pp.bloom_pipe_layout,
										 0, 1, &pp.bloom_sets[ i ], 0, nullptr );

				bloom_push bp{
					( 1.0f / static_cast<float>( in_t.width ) ) * ( i == 0 ? 1.0f : rad ),
					( 1.0f / static_cast<float>( in_t.height ) ) * ( i == 0 ? 1.0f : rad ),
					thresh, knee,
					i == 0 ? 0u : ( i < 4 ? 1u : 2u )
				};
				vkCmdPushConstants( command, pp.bloom_pipe_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( bp ), &bp );
				vkCmdDispatch( command, ( out_t.width + 7 ) / 8, ( out_t.height + 7 ) / 8, 1 );

				transition( command, out_t.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
							VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
							VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
				written[ k_bloom_dst[ i ] ] = true;
			}
			pp.bloom_initialized = true;
		}
		else if ( !pp.bloom_initialized )
		{
			transition( command, pp.bloom[ 0 ]->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
						0, VK_ACCESS_SHADER_READ_BIT,
						VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );
			pp.bloom_initialized = true;
		}

		// 3. Full-resolution compose pass
		transition( command, pp.dst->image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
					0, VK_ACCESS_SHADER_WRITE_BIT,
					VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT );

		vkCmdBindPipeline( command, VK_PIPELINE_BIND_POINT_COMPUTE, pp.compose_pipeline );
		vkCmdBindDescriptorSets( command, VK_PIPELINE_BIND_POINT_COMPUTE, pp.compose_pipe_layout,
								 0, 1, &pp.compose_set, 0, nullptr );
		vkCmdDispatch( command, ( extent.width + 7 ) / 8, ( extent.height + 7 ) / 8, 1 );

		// 4. Copy pp.dst -> game framebuffer and restore expected layout for overlay render pass
		transition( command, pp.dst->image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
					VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
					VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		transition( command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );

		vkCmdCopyImage( command, pp.dst->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
						VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );

		transition( command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, layout,
					VK_ACCESS_TRANSFER_WRITE_BIT,
					VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
					VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT );
	}
} // namespace xdraw
