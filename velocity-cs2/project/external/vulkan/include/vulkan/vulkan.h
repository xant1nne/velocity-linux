
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#ifndef VULKAN_H_
#define VULKAN_H_ 1

/*
** Copyright 2015-2025 The Khronos Group Inc.
**
** SPDX-License-Identifier: Apache-2.0
*/

#include <external/vulkan/include/vulkan/vk_platform.h>
#include <external/vulkan/include/vulkan/vulkan_core.h>

#ifdef VK_USE_PLATFORM_ANDROID_KHR
#include <external/vulkan/include/vulkan/vulkan_android.h>
#endif

#ifdef VK_USE_PLATFORM_FUCHSIA
#include <zircon/types.h>
#include <external/vulkan/include/vulkan/vulkan_fuchsia.h>
#endif

#ifdef VK_USE_PLATFORM_IOS_MVK
#include <external/vulkan/include/vulkan/vulkan_ios.h>
#endif


#ifdef VK_USE_PLATFORM_MACOS_MVK
#include <external/vulkan/include/vulkan/vulkan_macos.h>
#endif

#ifdef VK_USE_PLATFORM_METAL_EXT
#include <external/vulkan/include/vulkan/vulkan_metal.h>
#endif

#ifdef VK_USE_PLATFORM_VI_NN
#include <external/vulkan/include/vulkan/vulkan_vi.h>
#endif


#ifdef VK_USE_PLATFORM_WAYLAND_KHR
#include <external/vulkan/include/vulkan/vulkan_wayland.h>
#endif


#ifdef VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <external/vulkan/include/vulkan/vulkan_win32.h>
#endif


#ifdef VK_USE_PLATFORM_XCB_KHR
#include <xcb/xcb.h>
#include <external/vulkan/include/vulkan/vulkan_xcb.h>
#endif


#ifdef VK_USE_PLATFORM_XLIB_KHR
#include <X11/Xlib.h>
#include <external/vulkan/include/vulkan/vulkan_xlib.h>
#endif


#ifdef VK_USE_PLATFORM_DIRECTFB_EXT
#include <directfb.h>
#include <external/vulkan/include/vulkan/vulkan_directfb.h>
#endif


#ifdef VK_USE_PLATFORM_XLIB_XRANDR_EXT
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>
#include <external/vulkan/include/vulkan/vulkan_xlib_xrandr.h>
#endif


#ifdef VK_USE_PLATFORM_GGP
#include <ggp_c/vulkan_types.h>
#include <external/vulkan/include/vulkan/vulkan_ggp.h>
#endif


#ifdef VK_USE_PLATFORM_SCREEN_QNX
#include <screen/screen.h>
#include <external/vulkan/include/vulkan/vulkan_screen.h>
#endif


#ifdef VK_USE_PLATFORM_SCI
#include <nvscisync.h>
#include <nvscibuf.h>
#include "vulkan_sci.h"
#endif


#ifdef VK_ENABLE_BETA_EXTENSIONS
#include <external/vulkan/include/vulkan/vulkan_beta.h>
#endif

#endif // VULKAN_H_
