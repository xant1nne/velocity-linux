
// ================================================================================
// Проверенные сурсы в боте @imguisource_bot
// Официальный канал: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй канал: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <external/vulkan/include/vulkan/vulkan.h>
#include <array>
namespace xdraw {

	inline constexpr std::array<VkSubpassDependency, 2> gui_render_dependencies( )
	{
		std::array<VkSubpassDependency, 2> d{ };
		d[ 0 ].srcSubpass = VK_SUBPASS_EXTERNAL;
		d[ 0 ].dstSubpass = 0;
		d[ 0 ].srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		d[ 0 ].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		d[ 0 ].srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		d[ 0 ].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		d[ 1 ].srcSubpass = 0;
		d[ 1 ].dstSubpass = VK_SUBPASS_EXTERNAL;
		d[ 1 ].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		d[ 1 ].dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		d[ 1 ].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		d[ 1 ].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
		return d;
	}
} // namespace xdraw
