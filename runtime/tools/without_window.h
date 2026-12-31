// SPDX-License-Identifier: MPL-2.0
// For tools that draw without a window: what the renderer asks of one. Included once.
#pragma once
#include "vk/native_window.h"

#ifndef __ANDROID__
// there is no window
int32_t ANativeWindow_getWidth(ANativeWindow*) { return 0; }
int32_t ANativeWindow_getHeight(ANativeWindow*) { return 0; }
namespace gfx::native_window {
double display_rate() { return 60; }
bool mailbox_never_tears() { return false; }
bool covered(ANativeWindow*) { return false; }
bool window_system_enlarges(ANativeWindow*) { return false; }
int64_t slept() { return 0; }
#ifdef _WIN32
const char* vulkan_library() { return "vulkan-1.dll"; }
#elif defined(__APPLE__)
const char* vulkan_library() { return "libvulkan.1.dylib"; }
#else
const char* vulkan_library() { return "libvulkan.so.1"; }
#endif
std::vector<const char*> instance_extensions() { return {VK_KHR_SURFACE_EXTENSION_NAME}; }  // the device asks for swapchains
VkResult create_surface(VkInstance, ANativeWindow*, VkSurfaceKHR*) { return VK_ERROR_INITIALIZATION_FAILED; }
VkExtent2D extent(ANativeWindow*, const VkSurfaceCapabilitiesKHR&) { return {}; }
}  // namespace gfx::native_window
#endif
