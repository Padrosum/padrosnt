// The computer's Vulkan driver through Windows' vulkan-1.dll and pntvk.dll (driver/radeon), on x86-64 Linux: a triangle and a wide
// line in a window, whose pixels are read back; a file read into mapped memory; threads that are stopped in the middle of calls.
//   vk_window.exe [seconds]    shows the picture for so long, and tells the frames a second
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <windows.h>

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "vk_window_shaders.inc"

#define FUNCTIONS(F) \
    F(DestroyInstance) F(EnumeratePhysicalDevices) F(GetPhysicalDeviceProperties) F(GetPhysicalDeviceMemoryProperties) F(CreateDevice) \
    F(GetPhysicalDeviceSurfaceSupportKHR) F(GetPhysicalDeviceSurfaceCapabilitiesKHR) F(GetPhysicalDeviceSurfaceFormatsKHR) F(CreateWin32SurfaceKHR) \
    F(DestroySurfaceKHR) F(DestroyDevice) F(GetDeviceQueue) F(CreateSwapchainKHR) F(DestroySwapchainKHR) F(GetSwapchainImagesKHR) \
    F(AcquireNextImageKHR) F(QueuePresentKHR) F(CreateImageView) F(DestroyImageView) F(CreateRenderPass) F(CreateFramebuffer) F(DestroyFramebuffer) \
    F(CreateShaderModule) F(CreatePipelineLayout) F(CreateGraphicsPipelines) F(CreateCommandPool) F(AllocateCommandBuffers) \
    F(BeginCommandBuffer) F(EndCommandBuffer) F(CmdBeginRenderPass) F(CmdEndRenderPass) F(CmdBindPipeline) F(CmdSetViewport) \
    F(CmdSetScissor) F(CmdSetLineWidth) F(CmdDraw) F(QueueSubmit) F(DeviceWaitIdle) F(CreateSemaphore) F(CreateFence) F(WaitForFences) \
    F(ResetFences) F(GetFenceStatus) F(AllocateMemory) F(FreeMemory) F(MapMemory) F(EnumerateDeviceExtensionProperties)
#define F(n) static PFN_vk##n vk##n;
FUNCTIONS(F)
#undef F

static int g_failed = 0;
static void check(const char* what, bool good) {
    std::printf("%s: %s\n", what, good ? "ok" : "WRONG");
    std::fflush(stdout);
    g_failed += !good;
}
static void need(const char* what, VkResult r) {
    if (r == VK_SUCCESS) return;
    std::printf("%s: %d\n", what, int(r));
    std::fflush(stdout);
    ExitProcess(1);
}

static VkDevice dev;
static VkPhysicalDevice phys;
static VkQueue queue;
static VkSurfaceKHR surface;
static VkSwapchainKHR chain;
static VkRenderPass pass;
static VkPipeline triangle, line;
static VkExtent2D size;
static std::vector<VkImageView> views;
static std::vector<VkFramebuffer> buffers;
static HWND window;
constexpr uint32_t kFrames = 2;
static VkCommandBuffer cmds[kFrames];
static VkSemaphore got[kFrames];
static std::vector<VkSemaphore> drawn;
static VkFence done[kFrames];

static VkPipeline pipeline(VkPipelineLayout layout, VkPrimitiveTopology topology, const uint32_t* vs, size_t vs_size, const uint32_t* fs, size_t fs_size) {
    VkShaderModuleCreateInfo m{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkPipelineShaderStageCreateInfo stages[2]{};
    m.codeSize = vs_size, m.pCode = vs;
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, VK_NULL_HANDLE, "main", nullptr};
    need("vertex shader", vkCreateShaderModule(dev, &m, nullptr, &stages[0].module));
    m.codeSize = fs_size, m.pCode = fs;
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, VK_NULL_HANDLE, "main", nullptr};
    need("fragment shader", vkCreateShaderModule(dev, &m, nullptr, &stages[1].module));
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = topology;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState at{};
    at.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1, cb.pAttachments = &at;
    const VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_LINE_WIDTH};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 3, dyn};
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2, gp.pStages = stages, gp.pVertexInputState = &vi, gp.pInputAssemblyState = &ia, gp.pViewportState = &vp;
    gp.pRasterizationState = &rs, gp.pMultisampleState = &ms, gp.pColorBlendState = &cb, gp.pDynamicState = &ds;
    gp.layout = layout, gp.renderPass = pass;
    VkPipeline p;
    need("pipeline", vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &p));  // six arguments
    return p;
}

static void make_chain(VkPresentModeKHR mode) {
    VkSurfaceCapabilitiesKHR caps;
    need("capabilities", vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps));
    size = caps.currentExtent;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface, ci.minImageCount = 3, ci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM, ci.imageExtent = size, ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, ci.presentMode = mode, ci.clipped = VK_TRUE, ci.oldSwapchain = chain;
    VkSwapchainKHR made;
    need("swap chain", vkCreateSwapchainKHR(dev, &ci, nullptr, &made));
    if (chain) {
        vkDeviceWaitIdle(dev);
        for (auto f : buffers) vkDestroyFramebuffer(dev, f, nullptr);
        for (auto v : views) vkDestroyImageView(dev, v, nullptr);
        vkDestroySwapchainKHR(dev, chain, nullptr);
    }
    chain = made;
    uint32_t n = 0;
    vkGetSwapchainImagesKHR(dev, chain, &n, nullptr);
    std::vector<VkImage> images(n);
    vkGetSwapchainImagesKHR(dev, chain, &n, images.data());
    views.resize(n), buffers.resize(n);
    while (drawn.size() < n) {
        const VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        drawn.emplace_back();
        vkCreateSemaphore(dev, &si, nullptr, &drawn.back());
    }
    for (uint32_t i = 0; i < n; ++i) {
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = images[i], v.viewType = VK_IMAGE_VIEW_TYPE_2D, v.format = ci.imageFormat, v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        need("view", vkCreateImageView(dev, &v, nullptr, &views[i]));
        VkFramebufferCreateInfo f{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        f.renderPass = pass, f.attachmentCount = 1, f.pAttachments = &views[i], f.width = size.width, f.height = size.height, f.layers = 1;
        need("framebuffer", vkCreateFramebuffer(dev, &f, nullptr, &buffers[i]));
    }
}

static VkResult frame() {
    static uint32_t turn = 0;
    const uint32_t k = turn++ % kFrames;
    vkWaitForFences(dev, 1, &done[k], VK_TRUE, UINT64_MAX);
    uint32_t i = 0;
    VkResult r = vkAcquireNextImageKHR(dev, chain, UINT64_MAX, got[k], VK_NULL_HANDLE, &i);
    if (r != VK_SUCCESS) return r;
    vkResetFences(dev, 1, &done[k]);
    const VkCommandBuffer c = cmds[k];
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(c, &begin);
    VkClearValue clear{};
    clear.color.float32[2] = clear.color.float32[3] = 1;  // blue
    const VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pass, buffers[i], {{0, 0}, size}, 1, &clear};
    vkCmdBeginRenderPass(c, &rp, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport vp{0, 0, float(size.width), float(size.height), 0, 1};
    const VkRect2D sc{{0, 0}, size};
    vkCmdSetViewport(c, 0, 1, &vp);
    vkCmdSetScissor(c, 0, 1, &sc);
    vkCmdSetLineWidth(c, 8.0f);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, triangle);
    vkCmdDraw(c, 3, 1, 0, 0);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, line);
    vkCmdDraw(c, 2, 1, 0, 0);
    vkCmdEndRenderPass(c);
    vkEndCommandBuffer(c);
    const VkPipelineStageFlags at = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 1, &got[k], &at, 1, &c, 1, &drawn[i]};
    need("submit", vkQueueSubmit(queue, 1, &si, done[k]));
    const VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &drawn[i], 1, &chain, &i, nullptr};
    return vkQueuePresentKHR(queue, &pi);
}

static void messages() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}
static double seconds() {
    LARGE_INTEGER a, f;
    QueryPerformanceCounter(&a), QueryPerformanceFrequency(&f);
    return double(a.QuadPart) / double(f.QuadPart);
}
static double rate(double for_seconds) {
    const double start = seconds();
    int n = 0;
    while (seconds() - start < for_seconds) {
        messages();
        need("frame", frame());
        ++n;
    }
    return n / (seconds() - start);
}

static std::atomic<bool> g_stop{false};
static std::atomic<unsigned> g_calls{0}, g_bad{0};
static DWORD WINAPI caller(void*) {
    while (!g_stop) {
        if (vkGetFenceStatus(dev, done[0]) != VK_SUCCESS) ++g_bad;
        ++g_calls;
    }
    return 7;
}

int main(int argc, char** argv) {
    HMODULE lib = LoadLibraryW(L"vulkan-1.dll");
    if (!lib) return std::puts("no vulkan-1.dll"), 1;
    const auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(lib, "vkGetInstanceProcAddr")));
    const auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    const char* ie[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app, ici.enabledExtensionCount = 2, ici.ppEnabledExtensionNames = ie;
    VkInstance inst;
    need("instance", create(&ici, nullptr, &inst));
#define F(n) vk##n = reinterpret_cast<PFN_vk##n>(gipa(inst, "vk" #n));
    FUNCTIONS(F)
#undef F
    uint32_t n = 1;
    vkEnumeratePhysicalDevices(inst, &n, &phys);
    if (!n) return std::puts("no device"), 1;
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);
    std::printf("device: %s, vendor %x, Vulkan %u.%u\n", props.deviceName, props.vendorID, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion));

    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW, wc.hInstance = GetModuleHandleW(nullptr), wc.lpszClassName = L"vk_window";
    RegisterClassW(&wc);
    window = CreateWindowW(L"vk_window", L"Vulkan", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 660, 520, nullptr, nullptr, wc.hInstance, nullptr);
    messages();
    const VkWin32SurfaceCreateInfoKHR wsi{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, nullptr, 0, wc.hInstance, window};
    need("surface", vkCreateWin32SurfaceKHR(inst, &wsi, nullptr, &surface));
    VkBool32 can = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(phys, 0, surface, &can);
    check("the queue presents", can);

    const float one = 1;
    const VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &one};
    const char* de[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkPhysicalDeviceFeatures features{};
    features.wideLines = VK_TRUE;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1, dci.pQueueCreateInfos = &qi, dci.enabledExtensionCount = 1, dci.ppEnabledExtensionNames = de, dci.pEnabledFeatures = &features;
    need("device", vkCreateDevice(phys, &dci, nullptr, &dev));
    vkGetDeviceQueue(dev, 0, 0, &queue);

    VkAttachmentDescription att{};
    att.format = VK_FORMAT_B8G8R8A8_UNORM, att.samples = VK_SAMPLE_COUNT_1_BIT, att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount = 1, sub.pColorAttachments = &ref;
    VkRenderPassCreateInfo rpi{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rpi.attachmentCount = 1, rpi.pAttachments = &att, rpi.subpassCount = 1, rpi.pSubpasses = &sub;
    need("render pass", vkCreateRenderPass(dev, &rpi, nullptr, &pass));
    const VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout layout;
    need("layout", vkCreatePipelineLayout(dev, &li, nullptr, &layout));
    triangle = pipeline(layout, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, kTriangleVert, sizeof kTriangleVert, kRedFrag, sizeof kRedFrag);
    line = pipeline(layout, VK_PRIMITIVE_TOPOLOGY_LINE_LIST, kLineVert, sizeof kLineVert, kGreenFrag, sizeof kGreenFrag);
    const VkCommandPoolCreateInfo cpi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
    VkCommandPool pool;
    need("pool", vkCreateCommandPool(dev, &cpi, nullptr, &pool));
    const VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, kFrames};
    need("commands", vkAllocateCommandBuffers(dev, &cai, cmds));
    for (uint32_t i = 0; i < kFrames; ++i) {
        const VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        vkCreateSemaphore(dev, &si, nullptr, &got[i]);
        vkCreateFence(dev, &fi, nullptr, &done[i]);
    }

    auto look = [&](const char* when) {
        for (int i = 0; i < 4; ++i) need("frame", frame());
        Sleep(200);
        messages();
        HDC dc = GetDC(window);
        const int w = int(size.width), h = int(size.height);
        const COLORREF corner = GetPixel(dc, 5, 5), middle = GetPixel(dc, w / 2, h / 2);
        int green = 0;
        for (int y = 0; y < h / 2; ++y) green += GetPixel(dc, w / 2, y) == RGB(0, 255, 0);  // the line is horizontal, in the upper half
        ReleaseDC(window, dc);
        std::printf("%s: %dx%d, corner %06lx, middle %06lx, line %d\n", when, w, h, corner, middle, green);
        check("  the picture", corner == RGB(0, 0, 255) && middle == RGB(255, 0, 0) && green == 8);
    };
    make_chain(VK_PRESENT_MODE_FIFO_KHR);
    look("first size");
    SetWindowPos(window, nullptr, 40, 40, 460, 380, SWP_NOZORDER);
    messages();
    check("a new size makes the swap chain out of date", frame() == VK_ERROR_OUT_OF_DATE_KHR);
    make_chain(VK_PRESENT_MODE_FIFO_KHR);
    look("second size");

    const double fifo = rate(1);
    make_chain(VK_PRESENT_MODE_IMMEDIATE_KHR);
    const double fast = rate(1);
    std::printf("# frames a second: %.0f in step with the display, %.0f without\n", fifo, fast);
    check("in step with the display", fifo > 40 && fifo < 260 && fast > fifo);

    vkDeviceWaitIdle(dev);
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmds[0], &begin);
    double start = seconds();
    for (int i = 0; i < 1000000; ++i) vkCmdSetLineWidth(cmds[0], float(i & 7));
    const double cheap = (seconds() - start) * 1000;
    vkEndCommandBuffer(cmds[0]);
    start = seconds();
    for (int i = 0; i < 100000; ++i) vkGetFenceStatus(dev, done[0]);
    std::printf("# one call: %.0f ns, one that asks Linux: %.0f ns\n", cheap, (seconds() - start) * 10000);

    // Windows' kernel writes to memory that only Linux' driver knows.
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    uint32_t type = 0;
    while (type < mp.memoryTypeCount && !(mp.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) ++type;
    const VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, 1 << 20, type};
    VkDeviceMemory memory;
    need("memory", vkAllocateMemory(dev, &mai, nullptr, &memory));
    void* p = nullptr;
    need("map", vkMapMemory(dev, memory, 0, VK_WHOLE_SIZE, 0, &p));
    HANDLE file = CreateFileW(L"C:\\Windows\\System32\\ntdll.dll", GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    DWORD read = 0;
    const BOOL good = ReadFile(file, p, 1 << 20, &read, nullptr);
    check("a file is read into mapped memory", good && read == 1 << 20 && static_cast<char*>(p)[0] == 'M' && static_cast<char*>(p)[1] == 'Z');
    CloseHandle(file);
    vkFreeMemory(dev, memory, nullptr);

    HANDLE threads[4];
    for (auto& t : threads) t = CreateThread(nullptr, 0, caller, nullptr, 0, nullptr);
    int stopped = 0, stands = 0;
    for (int i = 0; i < 400; ++i) {
        HANDLE t = threads[i % 4];
        if (SuspendThread(t) == DWORD(-1)) continue;
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        stopped += GetThreadContext(t, &c) && c.Rip && c.Rsp;
        if (i % 40 == 0) {  // while all four stand, none makes calls
            for (int k = 0; k < 4; ++k) if (threads[k] != t) SuspendThread(threads[k]);
            Sleep(5);
            const unsigned before = g_calls;
            Sleep(10);
            stands += g_calls == before;
            for (int k = 0; k < 4; ++k) if (threads[k] != t) ResumeThread(threads[k]);
        }
        ResumeThread(t);
    }
    g_stop = true;
    check("threads end", WaitForMultipleObjects(4, threads, TRUE, 5000) == WAIT_OBJECT_0);
    DWORD code = 0;
    GetExitCodeThread(threads[0], &code);
    check("threads stop in the middle of calls", stopped == 400 && stands == 10 && !g_bad && code == 7);
    if (g_failed) std::printf("# stopped %d, stands %d, bad %u, code %lu\n", stopped, stands, g_bad.load(), code);

    if (argc > 1) std::printf("# %.0f frames a second\n", (make_chain(VK_PRESENT_MODE_FIFO_KHR), rate(std::atof(argv[1]))));
    vkDeviceWaitIdle(dev);
    vkDestroySwapchainKHR(dev, chain, nullptr);
    vkDestroySurfaceKHR(inst, surface, nullptr);
    vkDestroyDevice(dev, nullptr);
    vkDestroyInstance(inst, nullptr);
    check("the end", true);
    return g_failed;
}
