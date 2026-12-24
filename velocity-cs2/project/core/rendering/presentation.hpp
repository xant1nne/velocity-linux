
// ================================================================================
// Telegram bot: t.me/imguisource_bot
// Telegram channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Telegram channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once
#include <external/vulkan/include/vulkan/vulkan.h>
#include <cstring>
namespace velocity {

	inline bool supported_presentation( const VkPresentInfoKHR& info )
	{
		const void* chain = info.pNext;
		for ( unsigned depth = 0; chain; )
		{
			if ( depth++ >= 16 )
			{
				return false;
			}

			VkBaseInStructure header{ };
			std::memcpy( &header, chain, sizeof( header ) );
			const auto count_matches = [ & ]<class T>( ) {
				T value{ };
				std::memcpy( &value, chain, sizeof( value ) );
				return value.swapchainCount == info.swapchainCount;
			};
			switch ( header.sType )
			{
			case VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT:
				if ( !count_matches.operator( )<VkSwapchainPresentFenceInfoEXT>( ) )
				{
					return false;
				}
				break;
			case VK_STRUCTURE_TYPE_PRESENT_ID_KHR:
				if ( !count_matches.operator( )<VkPresentIdKHR>( ) )
				{
					return false;
				}
				break;
			case VK_STRUCTURE_TYPE_PRESENT_TIMES_INFO_GOOGLE:
				if ( !count_matches.operator( )<VkPresentTimesInfoGOOGLE>( ) )
				{
					return false;
				}
				break;
			case VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_MODE_INFO_EXT:
				if ( !count_matches.operator( )<VkSwapchainPresentModeInfoEXT>( ) )
				{
					return false;
				}
				break;

			default:
				return false;
			}
			chain = header.pNext;
		}
		return true;
	}
} // namespace velocity
