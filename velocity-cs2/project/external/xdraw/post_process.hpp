#pragma once
#include <external/xdraw/vulkan_renderer.hpp>

namespace xdraw {
	void initialize_post_process( VkDevice device, VkExtent2D extent, VkFormat format );
	void shutdown_post_process( );
	[[nodiscard]] bool post_process_ready( );
	[[nodiscard]] bool post_process_active( );
	void trigger_kill_shockwave( );
	void record_post_process( VkCommandBuffer command, VkImage image, VkExtent2D extent,
							  VkImageLayout layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR );
} // namespace xdraw
