// The driver as vulkan-1.dll sees it: which functions and extensions there are, and what belongs to which device.
#include "icd.hpp"

#include <cstring>
#include <unordered_map>
#include <vector>

#include "../common/hostvk.hpp"

namespace {

SRWLOCK g_lock = SRWLOCK_INIT;
std::unordered_map<VkInstance, Instance*> g_instances;
std::unordered_map<VkPhysicalDevice, Instance*> g_physicals;
std::unordered_map<VkDevice, Device*> g_devices;
struct QueueAt {
    Device* device;
    uint32_t family;
};
std::unordered_map<VkQueue, QueueAt> g_queues;

struct Shared {
    Shared() { AcquireSRWLockShared(&g_lock); }
    ~Shared() { ReleaseSRWLockShared(&g_lock); }
};
struct Exclusive {
    Exclusive() { AcquireSRWLockExclusive(&g_lock); }
    ~Exclusive() { ReleaseSRWLockExclusive(&g_lock); }
};

struct KmtEscape {
    UINT adapter, device;
    int type;
    UINT flags;
    void* data;
    UINT size;
    UINT context;
};

PFN_vkVoidFunction ask(uint32_t op, void* handle, const char* name) {
    using Fn = LONG(WINAPI*)(const KmtEscape*);
    static const Fn escape = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "D3DKMTEscape")));
    hostvk::Escape e;
    e.op = op;
    e.handle = reinterpret_cast<uint64_t>(handle);
    e.name = reinterpret_cast<uint64_t>(name);
    const KmtEscape k{0, 0, 0, 0, &e, sizeof e, 0};
    return escape && escape(&k) >= 0 ? reinterpret_cast<PFN_vkVoidFunction>(e.result) : nullptr;
}
PFN_vkVoidFunction host(VkInstance i, const char* name) { return ask(hostvk::Escape::Instance, i, name); }
template <class T> T host(VkInstance i, const char* name) { return reinterpret_cast<T>(host(i, name)); }

// Not for Windows programs: other systems' windows and handles, and what would call the program's functions from Linux.
bool hidden(const char* name) {
    static constexpr const char* kNames[] = {
        "VK_KHR_swapchain", "VK_KHR_surface", "VK_KHR_display", "VK_KHR_xcb_surface", "VK_KHR_xlib_surface", "VK_KHR_wayland_surface",
        "VK_KHR_display_swapchain", "VK_KHR_incremental_present", "VK_KHR_present_id", "VK_KHR_present_id2", "VK_KHR_present_wait",
        "VK_KHR_present_wait2", "VK_KHR_swapchain_mutable_format", "VK_KHR_get_display_properties2", "VK_KHR_shared_presentable_image",
        "VK_KHR_get_surface_capabilities2", "VK_KHR_surface_protected_capabilities", "VK_KHR_surface_maintenance1", "VK_KHR_swapchain_maintenance1",
        "VK_KHR_external_memory_fd", "VK_KHR_external_semaphore_fd", "VK_KHR_external_fence_fd", "VK_GOOGLE_display_timing",
        "VK_GOOGLE_hdcp_metadata", "VK_GOOGLE_incremental_present", "VK_AMD_display_native_hdr", "VK_AMD_buffer_marker_fd",
        "VK_KHR_calibrated_timestamps",
    };
    if (std::strncmp(name, "VK_EXT_", 7) == 0) {
        static constexpr const char* kParts[] = {"debug_utils", "debug_report", "device_memory_report", "surface", "swapchain", "display", "acquire_",
                                                 "headless", "present", "hdr_metadata", "dma_buf", "drm", "calibrated_timestamps",
                                                 // Windows' vulkan-1.dll (1.3.300) is older, and does not pass its vkGetPhysicalDevice function on.
                                                 "descriptor_heap"};
        for (const char* p : kParts)
            if (std::strstr(name + 7, p)) return true;
        return false;
    }
    for (const char* n : kNames)
        if (std::strcmp(n, name) == 0) return true;
    return false;
}

VkResult give(const std::vector<VkExtensionProperties>& all, uint32_t* count, VkExtensionProperties* out) {
    if (!out) {
        *count = uint32_t(all.size());
        return VK_SUCCESS;
    }
    const uint32_t n = *count < all.size() ? *count : uint32_t(all.size());
    std::memcpy(out, all.data(), n * sizeof *out);
    *count = n;
    return n < all.size() ? VK_INCOMPLETE : VK_SUCCESS;
}
void add(std::vector<VkExtensionProperties>& to, const char* name, uint32_t version) {
    VkExtensionProperties p{};
    std::strcpy(p.extensionName, name);
    p.specVersion = version;
    to.push_back(p);
}

VKAPI_ATTR VkResult VKAPI_CALL EnumerateInstanceExtensionProperties(const char* layer, uint32_t* count, VkExtensionProperties* out) {
    if (layer) return VK_ERROR_LAYER_NOT_PRESENT;
    const auto fn = host<PFN_vkEnumerateInstanceExtensionProperties>(nullptr, "vkEnumerateInstanceExtensionProperties");
    if (!fn) return VK_ERROR_INCOMPATIBLE_DRIVER;
    uint32_t n = 0;
    fn(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> all(n), ours;
    fn(nullptr, &n, all.data());
    for (uint32_t i = 0; i < n; ++i)
        if (!hidden(all[i].extensionName)) ours.push_back(all[i]);
    add(ours, VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_SURFACE_SPEC_VERSION);
    add(ours, VK_KHR_WIN32_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_SPEC_VERSION);
    add(ours, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME, VK_KHR_GET_SURFACE_CAPABILITIES_2_SPEC_VERSION);
    return give(ours, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks*, VkInstance* out) {
    const auto create = host<PFN_vkCreateInstance>(nullptr, "vkCreateInstance");
    if (!create) return VK_ERROR_INCOMPATIBLE_DRIVER;
    VkInstanceCreateInfo ci = *info;
    // vulkan-1.dll answers for debug messages; their functions, which may stand in this list, are Windows'.
    ci.pNext = nullptr;
    ci.enabledLayerCount = 0;
    std::vector<const char*> names;
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) {
        const char* n = info->ppEnabledExtensionNames[i];
        if (!hidden(n) && std::strcmp(n, VK_KHR_WIN32_SURFACE_EXTENSION_NAME) != 0) names.push_back(n);
    }
    ci.enabledExtensionCount = uint32_t(names.size());
    ci.ppEnabledExtensionNames = names.data();
    const VkResult r = create(&ci, nullptr, out);
    if (r != VK_SUCCESS) return r;
    auto* in = new Instance{};
    in->handle = *out;
#define F(n) in->n = host<PFN_vk##n>(*out, "vk" #n);
    PNT_INSTANCE_FUNCTIONS(F)
#undef F
    host(*out, "vkGetDeviceProcAddr");  // the kernel asks it later
    std::vector<VkPhysicalDevice> physicals;
    if (const auto list = host<PFN_vkEnumeratePhysicalDevices>(*out, "vkEnumeratePhysicalDevices")) {
        uint32_t n = 0;
        list(*out, &n, nullptr);
        physicals.resize(n);
        list(*out, &n, physicals.data());
    }
    Exclusive lk;
    g_instances[*out] = in;
    for (VkPhysicalDevice p : physicals) g_physicals[p] = in;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance i, const VkAllocationCallbacks*) {
    if (!i) return;
    Instance* in;
    {
        Exclusive lk;
        in = g_instances[i];
        g_instances.erase(i);
        for (auto it = g_physicals.begin(); it != g_physicals.end();) it = it->second == in ? g_physicals.erase(it) : std::next(it);
    }
    if (!in) return;
    in->DestroyInstance(i, nullptr);
    delete in;
}

Instance* instance_of(VkPhysicalDevice p) {
    Shared lk;
    const auto it = g_physicals.find(p);
    return it == g_physicals.end() ? nullptr : it->second;
}

VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice p, const char* layer, uint32_t* count, VkExtensionProperties* out) {
    if (layer) return VK_ERROR_LAYER_NOT_PRESENT;
    Instance* in = instance_of(p);
    if (!in) return VK_ERROR_INITIALIZATION_FAILED;
    uint32_t n = 0;
    in->EnumerateDeviceExtensionProperties(p, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> all(n), ours;
    in->EnumerateDeviceExtensionProperties(p, nullptr, &n, all.data());
    for (uint32_t i = 0; i < n; ++i)
        if (!hidden(all[i].extensionName)) ours.push_back(all[i]);
    add(ours, VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_SWAPCHAIN_SPEC_VERSION);
    return give(ours, count, out);
}

VKAPI_ATTR VkResult VKAPI_CALL no_layers(uint32_t* count, VkLayerProperties*) {
    *count = 0;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL no_device_layers(VkPhysicalDevice, uint32_t* count, VkLayerProperties*) {
    *count = 0;
    return VK_SUCCESS;
}

PFN_vkVoidFunction device_function(Device& d, const char* name) {
    host(d.instance->handle, name);
    return ask(hostvk::Escape::Device, d.handle, name);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice p, const VkDeviceCreateInfo* info, const VkAllocationCallbacks*, VkDevice* out) {
    Instance* in = instance_of(p);
    if (!in) return VK_ERROR_INITIALIZATION_FAILED;
    VkDeviceCreateInfo ci = *info;
    ci.enabledLayerCount = 0;
    std::vector<const char*> names;
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i)
        if (!hidden(info->ppEnabledExtensionNames[i])) names.push_back(info->ppEnabledExtensionNames[i]);
    // With these a semaphore or a fence is made ready without a queue: vkAcquireNextImageKHR has none.
    names.push_back("VK_KHR_external_semaphore_fd");
    names.push_back("VK_KHR_external_fence_fd");
    ci.enabledExtensionCount = uint32_t(names.size());
    ci.ppEnabledExtensionNames = names.data();
    const VkResult r = in->CreateDevice(p, &ci, nullptr, out);
    if (r != VK_SUCCESS) return r;
    auto* d = new Device{};
    d->handle = *out;
    d->physical = p;
    d->instance = in;
#define F(n) d->n = reinterpret_cast<PFN_vk##n>(device_function(*d, "vk" #n));
    PNT_DEVICE_FUNCTIONS(F)
#undef F
    Exclusive lk;
    g_devices[*out] = d;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice h, const VkAllocationCallbacks*) {
    Device* d = h ? device_of(h) : nullptr;
    if (!d) return;
    {
        Exclusive lk;
        g_devices.erase(h);
        for (auto it = g_queues.begin(); it != g_queues.end();) it = it->second.device == d ? g_queues.erase(it) : std::next(it);
    }
    d->DestroyDevice(h, nullptr);
    delete d;
}

void remember(Device* d, VkQueue q, uint32_t family) {
    if (!q) return;
    Exclusive lk;
    g_queues[q] = {d, family};
}
VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice h, uint32_t family, uint32_t index, VkQueue* out) {
    Device* d = device_of(h);
    d->GetDeviceQueue(h, family, index, out);
    remember(d, *out, family);
}
VKAPI_ATTR void VKAPI_CALL GetDeviceQueue2(VkDevice h, const VkDeviceQueueInfo2* info, VkQueue* out) {
    Device* d = device_of(h);
    d->GetDeviceQueue2(h, info, out);
    remember(d, *out, info->queueFamilyIndex);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice h, const char* name);

PFN_vkVoidFunction own(const char* name, bool device) {
#define OWN(n) if (std::strcmp(name, "vk" #n) == 0) return reinterpret_cast<PFN_vkVoidFunction>(n)
    OWN(DestroyDevice);
    OWN(GetDeviceQueue);
    OWN(GetDeviceQueue2);
    OWN(GetDeviceProcAddr);
    if (!device) {
        OWN(CreateInstance);
        OWN(DestroyInstance);
        OWN(EnumerateInstanceExtensionProperties);
        OWN(EnumerateDeviceExtensionProperties);
        OWN(CreateDevice);
        if (std::strcmp(name, "vkEnumerateInstanceLayerProperties") == 0) return reinterpret_cast<PFN_vkVoidFunction>(no_layers);
        if (std::strcmp(name, "vkEnumerateDeviceLayerProperties") == 0) return reinterpret_cast<PFN_vkVoidFunction>(no_device_layers);
    }
#undef OWN
    return swapchain_function(name, device);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice h, const char* name) {
    if (const auto f = own(name, true)) return f;
    Device* d = device_of(h);
    return d ? device_function(*d, name) : nullptr;
}

}  // namespace

Device* device_of(VkDevice h) {
    Shared lk;
    const auto it = g_devices.find(h);
    return it == g_devices.end() ? nullptr : it->second;
}
Device* device_of(VkQueue q, uint32_t& family) {
    Shared lk;
    const auto it = g_queues.find(q);
    if (it == g_queues.end()) return nullptr;
    family = it->second.family;
    return it->second.device;
}

extern "C" {

VKAPI_ATTR VkResult VKAPI_CALL vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t* version) {
    if (*version > 5) *version = 5;
    return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance i, const char* name) {
    if (const auto f = own(name, false)) return f;
    if (std::strcmp(name, "vkGetInstanceProcAddr") == 0) return reinterpret_cast<PFN_vkVoidFunction>(vk_icdGetInstanceProcAddr);
    return host(i, name);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetPhysicalDeviceProcAddr(VkInstance i, const char* name) {
    // vulkan-1.dll wants to know which functions it has not heard of take a VkPhysicalDevice.
    if (std::strncmp(name, "vkGetPhysicalDevice", 19) != 0) return nullptr;
    return vk_icdGetInstanceProcAddr(i, name);
}

}
