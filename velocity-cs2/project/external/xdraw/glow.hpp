
// ================================================================================
// >> TG BOT: @imguisource_bot
// >> CHANNEL: @ImGui_Source_FIXNEY (ImGui Source)
// >> BACKUP: @il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <external/xdraw/vulkan_renderer.hpp>
#include <external/imgui/imgui.h>
namespace xdraw {
	struct glow_callback_context {
		VkCommandBuffer command;
		const VkRenderPassBeginInfo* resume;
	};
	void prepare_glow( VkRenderPass main_pass, VkExtent2D extent );
	void shutdown_glow( );
	texture* glow_texture( );
	void begin_glow( const ImDrawList*, const ImDrawCmd* );
	void composite_glow( const ImDrawList*, const ImDrawCmd* );
} // namespace xdraw
