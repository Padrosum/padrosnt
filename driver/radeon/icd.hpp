// pntvk.dll on x86-64 Linux: the Vulkan driver that Windows' vulkan-1.dll loads. The computer's own driver does the work
// (kernel/src/hostvk.cpp); here is what it cannot know of: Windows' windows, and with them the swap chains (swapchain.cpp).
#pragma once
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>

#include <vulkan/vk_icd.h>
#include <vulkan/vulkan.h>

#include <cstdint>

// What this side calls itself.
#define PNT_INSTANCE_FUNCTIONS(F) \
    F(DestroyInstance) F(EnumerateDeviceExtensionProperties) F(CreateDevice) F(GetPhysicalDeviceMemoryProperties) \
    F(GetPhysicalDeviceQueueFamilyProperties) F(GetPhysicalDeviceFormatProperties)
#define PNT_DEVICE_FUNCTIONS(F) \
    F(DestroyDevice) F(GetDeviceQueue) F(GetDeviceQueue2) F(CreateImage) F(DestroyImage) F(GetImageMemoryRequirements) F(BindImageMemory) \
    F(CreateBuffer) F(DestroyBuffer) F(GetBufferMemoryRequirements) F(BindBufferMemory) F(AllocateMemory) F(FreeMemory) F(MapMemory) \
    F(CreateCommandPool) F(DestroyCommandPool) F(AllocateCommandBuffers) F(BeginCommandBuffer) F(EndCommandBuffer) F(CmdPipelineBarrier) \
    F(CmdCopyImageToBuffer) F(QueueSubmit) F(QueueWaitIdle) F(CreateFence) F(DestroyFence) F(WaitForFences) F(ResetFences) \
    F(ImportSemaphoreFdKHR) F(ImportFenceFdKHR)

struct Instance {
    VkInstance handle;
#define F(n) PFN_vk##n n;
    PNT_INSTANCE_FUNCTIONS(F)
#undef F
};

struct Device {
    VkDevice handle;
    VkPhysicalDevice physical;
    Instance* instance;
#define F(n) PFN_vk##n n;
    PNT_DEVICE_FUNCTIONS(F)
#undef F
};

Device* device_of(VkDevice d);
Device* device_of(VkQueue q, uint32_t& family);
PFN_vkVoidFunction swapchain_function(const char* name, bool device);  // of swapchain.cpp
