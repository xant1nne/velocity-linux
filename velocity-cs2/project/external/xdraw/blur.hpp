
// ================================================================================
// Verified source from @imguisource_bot
// Main chat/ch: @ImGui_Source_FIXNEY (ImGui Source)
// Reserve: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <external/xdraw/vulkan_renderer.hpp>
namespace xdraw {
	void initialize_blur( VkDevice device, VkExtent2D extent, VkFormat format );
	void shutdown_blur( );
	texture* background_blur_texture( );
	void record_background_blur( VkCommandBuffer command, VkImage image, VkExtent2D extent,
								 VkImageLayout layout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR );
	bool blur_requested( );
} // namespace xdraw
