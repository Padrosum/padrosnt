// Swap chains in Windows' windows. The images are ordinary ones of the computer's driver. When one is presented the card copies it to
// memory that the processor can read, and a thread of the swap chain puts it into the window with GDI, at the pace of the display.
#include "icd.hpp"

#include <cstring>
#include <deque>
#include <vector>

namespace {

struct Guard {
    CRITICAL_SECTION& cs;
    explicit Guard(CRITICAL_SECTION& c) : cs(c) { EnterCriticalSection(&cs); }
    ~Guard() { LeaveCriticalSection(&cs); }
};

struct Commands {
    uint32_t family;
    VkCommandPool pool;
    std::vector<VkCommandBuffer> buffers;  // one per image
};

struct Image {
    enum State { Free, Acquired, Queued } state = Free;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE, pixels_memory = VK_NULL_HANDLE;
    VkBuffer pixels = VK_NULL_HANDLE;
    void* bits = nullptr;
    VkFence copied = VK_NULL_HANDLE;
    bool copying = false;  // `copied` was given to a queue
};

struct Swapchain {
    Device* d;
    HWND window;
    VkExtent2D extent;
    VkPresentModeKHR mode;
    bool rgba;  // red is the first byte
    std::vector<Image> images;
    std::vector<Commands> commands;
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE changed;  // an image is free, or there is one to show, or it ends
    std::deque<uint32_t> queue;
    uint32_t next = 0;
    bool ending = false, retired = false, lost = false;
    HANDLE thread = nullptr;
};

Swapchain* of(VkSwapchainKHR s) { return reinterpret_cast<Swapchain*>(s); }
// A surface is made here (interface version 3 of drivers and later): what vulkan-1.dll would make itself differs between its versions.
struct Surface {
    HWND window;
};
HWND window_of(VkSurfaceKHR s) { return reinterpret_cast<const Surface*>(s)->window; }

constexpr VkFormat kFormats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB};
constexpr VkPresentModeKHR kModes[] = {VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};

template <class T, class U> VkResult give(const T* all, uint32_t size, uint32_t* count, U* out, void (*put)(U&, const T&)) {
    if (!out) {
        *count = size;
        return VK_SUCCESS;
    }
    const uint32_t n = *count < size ? *count : size;
    for (uint32_t i = 0; i < n; ++i) put(out[i], all[i]);
    *count = n;
    return n < size ? VK_INCOMPLETE : VK_SUCCESS;
}

VkExtent2D size_of(HWND w) {
    RECT r{};
    GetClientRect(w, &r);
    return {uint32_t(r.right), uint32_t(r.bottom)};
}

// ---- surfaces ----

VKAPI_ATTR VkResult VKAPI_CALL CreateWin32SurfaceKHR(VkInstance, const VkWin32SurfaceCreateInfoKHR* ci, const VkAllocationCallbacks*, VkSurfaceKHR* out) {
    *out = reinterpret_cast<VkSurfaceKHR>(new Surface{ci->hwnd});
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL DestroySurfaceKHR(VkInstance, VkSurfaceKHR s, const VkAllocationCallbacks*) { delete reinterpret_cast<Surface*>(s); }

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceSupportKHR(VkPhysicalDevice, uint32_t, VkSurfaceKHR, VkBool32* yes) {
    *yes = VK_TRUE;  // every kind of queue can copy
    return VK_SUCCESS;
}
VKAPI_ATTR VkBool32 VKAPI_CALL GetPhysicalDeviceWin32PresentationSupportKHR(VkPhysicalDevice, uint32_t) { return VK_TRUE; }

VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice, VkSurfaceKHR s, VkSurfaceCapabilitiesKHR* c) {
    const HWND w = window_of(s);
    if (!IsWindow(w)) return VK_ERROR_SURFACE_LOST_KHR;
    *c = {};
    c->minImageCount = 2;
    c->maxImageCount = 16;
    c->currentExtent = c->minImageExtent = c->maxImageExtent = size_of(w);
    c->maxImageArrayLayers = 1;
    c->supportedTransforms = c->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    c->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    c->supportedUsageFlags = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceCapabilities2KHR(VkPhysicalDevice p, const VkPhysicalDeviceSurfaceInfo2KHR* i, VkSurfaceCapabilities2KHR* c) {
    return GetPhysicalDeviceSurfaceCapabilitiesKHR(p, i->surface, &c->surfaceCapabilities);
}
VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* n, VkSurfaceFormatKHR* out) {
    return give<VkFormat, VkSurfaceFormatKHR>(kFormats, 4, n, out, [](VkSurfaceFormatKHR& o, const VkFormat& f) { o = {f, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}; });
}
VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfaceFormats2KHR(VkPhysicalDevice, const VkPhysicalDeviceSurfaceInfo2KHR*, uint32_t* n, VkSurfaceFormat2KHR* out) {
    return give<VkFormat, VkSurfaceFormat2KHR>(kFormats, 4, n, out,
                                               [](VkSurfaceFormat2KHR& o, const VkFormat& f) { o.surfaceFormat = {f, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}; });
}
VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice, VkSurfaceKHR, uint32_t* n, VkPresentModeKHR* out) {
    return give<VkPresentModeKHR, VkPresentModeKHR>(kModes, 3, n, out, [](VkPresentModeKHR& o, const VkPresentModeKHR& m) { o = m; });
}
VKAPI_ATTR VkResult VKAPI_CALL GetPhysicalDevicePresentRectanglesKHR(VkPhysicalDevice, VkSurfaceKHR s, uint32_t* n, VkRect2D* out) {
    const VkExtent2D e = size_of(window_of(s));
    return give<VkExtent2D, VkRect2D>(&e, 1, n, out, [](VkRect2D& o, const VkExtent2D& x) { o = {{0, 0}, x}; });
}
VKAPI_ATTR VkResult VKAPI_CALL GetDeviceGroupPresentCapabilitiesKHR(VkDevice, VkDeviceGroupPresentCapabilitiesKHR* c) {
    std::memset(c->presentMask, 0, sizeof c->presentMask);
    c->presentMask[0] = 1;
    c->modes = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL GetDeviceGroupSurfacePresentModesKHR(VkDevice, VkSurfaceKHR, VkDeviceGroupPresentModeFlagsKHR* m) {
    *m = VK_DEVICE_GROUP_PRESENT_MODE_LOCAL_BIT_KHR;
    return VK_SUCCESS;
}

// ---- showing ----

void show(Swapchain& s, const Image& im) {
    struct {
        BITMAPINFOHEADER h;
        DWORD masks[3];
    } bi{};
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = LONG(s.extent.width);
    bi.h.biHeight = -LONG(s.extent.height);
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 32;
    bi.h.biCompression = s.rgba ? BI_BITFIELDS : BI_RGB;
    bi.masks[0] = 0xFF, bi.masks[1] = 0xFF00, bi.masks[2] = 0xFF0000;
    if (HDC dc = GetDC(s.window)) {
        SetDIBitsToDevice(dc, 0, 0, s.extent.width, s.extent.height, 0, 0, 0, s.extent.height, im.bits, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS);
        ReleaseDC(s.window, dc);
    }
}

DWORD WINAPI shower(void* p) {
    Swapchain& s = *static_cast<Swapchain*>(p);
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    const DWORD hz = EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1 ? mode.dmDisplayFrequency : 60;
    LARGE_INTEGER frequency, now;
    QueryPerformanceFrequency(&frequency);
    const LONGLONG each = frequency.QuadPart / hz;
    LONGLONG due = 0;
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 2 /* high resolution */, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    for (;;) {
        {
            Guard lk(s.lock);
            while (s.queue.empty() && !s.ending) SleepConditionVariableCS(&s.changed, &s.lock, INFINITE);
            if (s.ending) break;
        }
        if (s.mode != VK_PRESENT_MODE_IMMEDIATE_KHR && timer) {
            QueryPerformanceCounter(&now);
            if (now.QuadPart < due) {
                LARGE_INTEGER wait;
                wait.QuadPart = -((due - now.QuadPart) * 10000000 / frequency.QuadPart);
                if (wait.QuadPart && SetWaitableTimer(timer, &wait, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100);
                due += each;
            } else {
                due = now.QuadPart + each;
            }
        }
        uint32_t i;
        {
            Guard lk(s.lock);
            i = s.queue.front();  // with MAILBOX the newest, which has taken the place of those before it
            s.queue.pop_front();
        }
        Image& im = s.images[i];
        const bool good = s.d->WaitForFences(s.d->handle, 1, &im.copied, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
        if (good) show(s, im);
        Guard lk(s.lock);
        s.lost |= !good;
        im.state = Image::Free;
        WakeAllConditionVariable(&s.changed);
    }
    if (timer) CloseHandle(timer);
    return 0;
}

// ---- swap chains ----

uint32_t memory_type(Device& d, uint32_t allowed, std::initializer_list<VkMemoryPropertyFlags> wishes) {
    VkPhysicalDeviceMemoryProperties m;
    d.instance->GetPhysicalDeviceMemoryProperties(d.physical, &m);
    for (const VkMemoryPropertyFlags want : wishes)
        for (uint32_t i = 0; i < m.memoryTypeCount; ++i)
            if ((allowed >> i & 1) && (m.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}

VkResult allocate(Device& d, const VkMemoryRequirements& r, std::initializer_list<VkMemoryPropertyFlags> wishes, const void* next, VkDeviceMemory* out) {
    const uint32_t type = memory_type(d, r.memoryTypeBits, wishes);
    if (type == UINT32_MAX) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, next, r.size, type};
    return d.AllocateMemory(d.handle, &info, nullptr, out);
}

VkResult make_image(Swapchain& s, const VkSwapchainCreateInfoKHR& ci, Image& im) {
    Device& d = *s.d;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    // Formats that the program may see the images with are in the list that follows its own structure.
    for (auto* n = static_cast<const VkBaseInStructure*>(ci.pNext); n; n = n->pNext)
        if (n->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) info.pNext = n;
    if (ci.flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = ci.imageFormat;
    info.extent = {ci.imageExtent.width, ci.imageExtent.height, 1};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = ci.imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.sharingMode = ci.imageSharingMode;
    info.queueFamilyIndexCount = ci.queueFamilyIndexCount;
    info.pQueueFamilyIndices = ci.pQueueFamilyIndices;
    VkResult r = d.CreateImage(d.handle, &info, nullptr, &im.image);
    if (r != VK_SUCCESS) return r;
    VkMemoryRequirements need;
    d.GetImageMemoryRequirements(d.handle, im.image, &need);
    const VkMemoryDedicatedAllocateInfo alone{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, im.image, VK_NULL_HANDLE};
    if ((r = allocate(d, need, {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0}, &alone, &im.memory)) != VK_SUCCESS) return r;
    if ((r = d.BindImageMemory(d.handle, im.image, im.memory, 0)) != VK_SUCCESS) return r;

    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = VkDeviceSize(ci.imageExtent.width) * ci.imageExtent.height * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if ((r = d.CreateBuffer(d.handle, &buffer, nullptr, &im.pixels)) != VK_SUCCESS) return r;
    d.GetBufferMemoryRequirements(d.handle, im.pixels, &need);
    constexpr VkMemoryPropertyFlags kSeen = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if ((r = allocate(d, need, {kSeen | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, kSeen}, nullptr, &im.pixels_memory)) != VK_SUCCESS) return r;
    if ((r = d.BindBufferMemory(d.handle, im.pixels, im.pixels_memory, 0)) != VK_SUCCESS) return r;
    if ((r = d.MapMemory(d.handle, im.pixels_memory, 0, VK_WHOLE_SIZE, 0, &im.bits)) != VK_SUCCESS) return r;
    const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    return d.CreateFence(d.handle, &fence, nullptr, &im.copied);
}

void destroy(Swapchain* s) {
    Device& d = *s->d;
    if (s->thread) {
        {
            Guard lk(s->lock);
            s->ending = true;
            WakeAllConditionVariable(&s->changed);
        }
        // It may be about to draw into a window whose thread is this one: that one's messages have to go on.
        while (MsgWaitForMultipleObjects(1, &s->thread, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) {
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        }
        CloseHandle(s->thread);
    }
    for (const Image& im : s->images)
        if (im.copying) d.WaitForFences(d.handle, 1, &im.copied, VK_TRUE, UINT64_MAX);
    for (const Commands& c : s->commands) d.DestroyCommandPool(d.handle, c.pool, nullptr);
    for (const Image& im : s->images) {
        d.DestroyFence(d.handle, im.copied, nullptr);
        d.DestroyBuffer(d.handle, im.pixels, nullptr);
        d.FreeMemory(d.handle, im.pixels_memory, nullptr);
        d.DestroyImage(d.handle, im.image, nullptr);
        d.FreeMemory(d.handle, im.memory, nullptr);
    }
    DeleteCriticalSection(&s->lock);
    delete s;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice h, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks*, VkSwapchainKHR* out) {
    *out = VK_NULL_HANDLE;
    if (ci->oldSwapchain) {
        Guard lk(of(ci->oldSwapchain)->lock);
        of(ci->oldSwapchain)->retired = true;
    }
    const HWND w = window_of(ci->surface);
    if (!IsWindow(w)) return VK_ERROR_SURFACE_LOST_KHR;
    if (!ci->imageExtent.width || !ci->imageExtent.height) return VK_ERROR_INITIALIZATION_FAILED;
    auto* s = new Swapchain{};
    s->d = device_of(h);
    s->window = w;
    s->extent = ci->imageExtent;
    s->mode = ci->presentMode;
    s->rgba = ci->imageFormat == VK_FORMAT_R8G8B8A8_UNORM || ci->imageFormat == VK_FORMAT_R8G8B8A8_SRGB;
    InitializeCriticalSection(&s->lock);
    InitializeConditionVariable(&s->changed);
    s->images.resize(ci->minImageCount < 2 ? 2 : ci->minImageCount);
    for (Image& im : s->images)
        if (const VkResult r = make_image(*s, *ci, im); r != VK_SUCCESS) {
            destroy(s);
            return r;
        }
    s->thread = CreateThread(nullptr, 0, shower, s, 0, nullptr);
    if (!s->thread) {
        destroy(s);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    *out = reinterpret_cast<VkSwapchainKHR>(s);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice, VkSwapchainKHR s, const VkAllocationCallbacks*) {
    if (s) destroy(of(s));
}

VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice, VkSwapchainKHR s, uint32_t* n, VkImage* out) {
    return give<Image, VkImage>(of(s)->images.data(), uint32_t(of(s)->images.size()), n, out, [](VkImage& o, const Image& i) { o = i.image; });
}

VkResult state_of(const Swapchain& s) {
    if (s.lost) return VK_ERROR_DEVICE_LOST;
    if (!IsWindow(s.window)) return VK_ERROR_SURFACE_LOST_KHR;
    const VkExtent2D now = size_of(s.window);
    return s.retired || now.width != s.extent.width || now.height != s.extent.height ? VK_ERROR_OUT_OF_DATE_KHR : VK_SUCCESS;
}

VkResult acquire(VkDevice h, VkSwapchainKHR sc, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* index) {
    Swapchain& s = *of(sc);
    if (const VkResult r = state_of(s); r != VK_SUCCESS) return r;
    const ULONGLONG start = GetTickCount64(), ms = timeout / 1000000 + (timeout % 1000000 != 0);
    {
        Guard lk(s.lock);
        for (;;) {
            uint32_t i = 0;
            const uint32_t n = uint32_t(s.images.size());
            while (i < n && s.images[(s.next + i) % n].state != Image::Free) ++i;
            if (i < n) {
                *index = (s.next + i) % n;
                s.next = (*index + 1) % n;
                s.images[*index].state = Image::Acquired;
                break;
            }
            if (!timeout) return VK_NOT_READY;
            const ULONGLONG gone = GetTickCount64() - start;
            if (gone >= ms) return VK_TIMEOUT;
            const ULONGLONG left = ms - gone;
            SleepConditionVariableCS(&s.changed, &s.lock, left > 0x7FFFFFFF ? INFINITE : DWORD(left));
        }
    }
    // One that was never shown may still be on its way to its memory.
    if (s.images[*index].copying) s.d->WaitForFences(h, 1, &s.images[*index].copied, VK_TRUE, UINT64_MAX);
    // The image is free now, so what the program waits for has happened: that is what the file -1 says.
    Device& d = *s.d;
    VkResult r = VK_SUCCESS;
    if (semaphore) {
        VkImportSemaphoreFdInfoKHR info{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
        info.semaphore = semaphore;
        info.flags = VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
        info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
        info.fd = -1;
        r = d.ImportSemaphoreFdKHR(h, &info);
    }
    if (fence && r == VK_SUCCESS) {
        VkImportFenceFdInfoKHR info{VK_STRUCTURE_TYPE_IMPORT_FENCE_FD_INFO_KHR};
        info.fence = fence;
        info.flags = VK_FENCE_IMPORT_TEMPORARY_BIT;
        info.handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT;
        info.fd = -1;
        r = d.ImportFenceFdKHR(h, &info);
    }
    if (r != VK_SUCCESS) {
        Guard lk(s.lock);
        s.images[*index].state = Image::Free;
        WakeAllConditionVariable(&s.changed);
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice h, VkSwapchainKHR s, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* index) {
    return acquire(h, s, timeout, semaphore, fence, index);
}
VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice h, const VkAcquireNextImageInfoKHR* i, uint32_t* index) {
    return acquire(h, i->swapchain, i->timeout, i->semaphore, i->fence, index);
}

// The commands that copy each image to its memory, for queues of one family. Made once.
VkResult commands_for(Swapchain& s, uint32_t family, uint32_t index, VkCommandBuffer& out) {
    for (const Commands& c : s.commands)
        if (c.family == family) return out = c.buffers[index], VK_SUCCESS;
    Device& d = *s.d;
    Commands c{family, VK_NULL_HANDLE, std::vector<VkCommandBuffer>(s.images.size())};
    const VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, family};
    VkResult r = d.CreateCommandPool(d.handle, &pool, nullptr, &c.pool);
    if (r != VK_SUCCESS) return r;
    const VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, c.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, uint32_t(c.buffers.size())};
    r = d.AllocateCommandBuffers(d.handle, &info, c.buffers.data());
    for (size_t i = 0; i < s.images.size() && r == VK_SUCCESS; ++i) {
        const VkCommandBuffer b = c.buffers[i];
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        if ((r = d.BeginCommandBuffer(b, &begin)) != VK_SUCCESS) break;
        VkImageMemoryBarrier m{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        m.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        m.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        m.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        m.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        m.srcQueueFamilyIndex = m.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        m.image = s.images[i].image;
        m.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        d.CmdPipelineBarrier(b, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &m);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {s.extent.width, s.extent.height, 1};
        d.CmdCopyImageToBuffer(b, m.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.images[i].pixels, 1, &copy);
        VkBufferMemoryBarrier seen{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        seen.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        seen.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        seen.srcQueueFamilyIndex = seen.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        seen.buffer = s.images[i].pixels;
        seen.size = VK_WHOLE_SIZE;
        m.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        m.dstAccessMask = 0;
        m.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        m.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        d.CmdPipelineBarrier(b, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 1, &seen, 1, &m);
        r = d.EndCommandBuffer(b);
    }
    if (r != VK_SUCCESS) {
        d.DestroyCommandPool(d.handle, c.pool, nullptr);
        return r;
    }
    out = c.buffers[index];
    s.commands.push_back(std::move(c));
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue q, const VkPresentInfoKHR* p) {
    uint32_t family = 0;
    Device* d = device_of(q, family);
    if (!d) return VK_ERROR_DEVICE_LOST;
    const std::vector<VkPipelineStageFlags> stages(p->waitSemaphoreCount, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkResult all = VK_SUCCESS;
    for (uint32_t i = 0; i < p->swapchainCount; ++i) {
        Swapchain& s = *of(p->pSwapchains[i]);
        const uint32_t index = p->pImageIndices[i];
        Image& im = s.images[index];
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkResult r = commands_for(s, family, index, commands);
        if (r == VK_SUCCESS) r = d->ResetFences(d->handle, 1, &im.copied);
        if (r == VK_SUCCESS) {
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            if (i == 0) {
                submit.waitSemaphoreCount = p->waitSemaphoreCount;
                submit.pWaitSemaphores = p->pWaitSemaphores;
                submit.pWaitDstStageMask = stages.data();
            } else {
                d->QueueWaitIdle(q);  // the semaphores were for all of them
            }
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &commands;
            r = d->QueueSubmit(q, 1, &submit, im.copied);
        }
        {
            Guard lk(s.lock);
            if (r == VK_SUCCESS) {
                im.copying = true;
                im.state = Image::Queued;
                if (s.mode == VK_PRESENT_MODE_MAILBOX_KHR) {
                    for (const uint32_t old : s.queue) s.images[old].state = Image::Free;
                    s.queue.clear();
                }
                s.queue.push_back(index);
            } else {
                im.state = Image::Free;
            }
            WakeAllConditionVariable(&s.changed);
        }
        if (r == VK_SUCCESS) r = state_of(s);
        if (p->pResults) p->pResults[i] = r;
        if (all == VK_SUCCESS) all = r;
    }
    return all;
}

}  // namespace

PFN_vkVoidFunction swapchain_function(const char* name, bool device) {
#define OWN(n) if (std::strcmp(name, "vk" #n) == 0) return reinterpret_cast<PFN_vkVoidFunction>(n)
    OWN(CreateSwapchainKHR);
    OWN(DestroySwapchainKHR);
    OWN(GetSwapchainImagesKHR);
    OWN(AcquireNextImageKHR);
    OWN(AcquireNextImage2KHR);
    OWN(QueuePresentKHR);
    OWN(GetDeviceGroupPresentCapabilitiesKHR);
    OWN(GetDeviceGroupSurfacePresentModesKHR);
    if (device) return nullptr;
    OWN(CreateWin32SurfaceKHR);
    OWN(DestroySurfaceKHR);
    OWN(GetPhysicalDeviceSurfaceSupportKHR);
    OWN(GetPhysicalDeviceWin32PresentationSupportKHR);
    OWN(GetPhysicalDeviceSurfaceCapabilitiesKHR);
    OWN(GetPhysicalDeviceSurfaceCapabilities2KHR);
    OWN(GetPhysicalDeviceSurfaceFormatsKHR);
    OWN(GetPhysicalDeviceSurfaceFormats2KHR);
    OWN(GetPhysicalDeviceSurfacePresentModesKHR);
    OWN(GetPhysicalDevicePresentRectanglesKHR);
#undef OWN
    return nullptr;
}
