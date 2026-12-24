
// ================================================================================
// Telegram: @imguisource_bot | Join ImGui Source (t.me/ImGui_Source_FIXNEY) & shit src 🧨 (t.me/il2cpp_src)
// ================================================================================

#pragma once
#include <external/vulkan/include/vulkan/vulkan.h>
#include <memory>
#include <cstdint>
namespace xdraw {
	struct texture {
		VkDevice device{ };
		VkImage image{ };
		VkDeviceMemory memory{ };
		VkImageView view{ };
		VkSampler sampler{ };
		VkDescriptorSet descriptor{ };
		int width{ }, height{ };
		uint32_t mip_levels{ 1 };
		bool uploaded{ };
		bool owns_image{ true };
		void release( );
		~texture( );
	};
	void attach_renderer( VkPhysicalDevice physical, VkDevice device, VkQueue queue, uint32_t family,
						  PFN_vkGetPhysicalDeviceMemoryProperties memory_query = nullptr, bool srgb_target = false );
	void detach_renderer( );
	struct renderer_context {
		VkDevice device;
		VkPhysicalDeviceMemoryProperties memory;
		VkSampleCountFlags color_samples{ }, depth_samples{ };
	};
	renderer_context current_renderer( );
	void wait_renderer_idle( );
	std::shared_ptr<texture> create_srv_from_rgba( const std::uint8_t* pixels, int width, int height,
												   bool mipmaps = true );
	std::shared_ptr<texture> create_render_texture( int width, int height, VkImageUsageFlags usage,
													VkFormat format = VK_FORMAT_R8G8B8A8_UNORM, uint32_t mip_levels = 1,
													VkFilter filter = VK_FILTER_NEAREST );
	std::shared_ptr<texture> wrap_external_image( VkImage external_image, VkFormat format, int width, int height,
												  VkFilter filter = VK_FILTER_LINEAR, bool force_opaque_alpha = false );
	void update_texture( texture& target, const std::uint8_t* pixels, int width, int height );
} // namespace xdraw
