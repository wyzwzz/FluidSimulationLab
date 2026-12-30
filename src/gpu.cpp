#include "lab.hpp"
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

void check(VkResult r) {
    if (r != VK_SUCCESS)
        throw std::runtime_error("Vulkan error " + std::to_string(r));
}

static VKAPI_ATTR VkBool32 VKAPI_CALL debugMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                   VkDebugUtilsMessageTypeFlagsEXT,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* info,
                                                   void* data) {
    auto& g = *static_cast<Gpu*>(data);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
        ++g.errors;
    else
        ++g.warnings;
    std::cerr << info->pMessage << '\n';
    return VK_FALSE;
}

void Gpu::init(bool validation, bool automated, bool vsync, int width, int height) {
    if (!glfwInit() || !glfwVulkanSupported())
        throw std::runtime_error("GLFW or Vulkan unavailable");
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_FOCUSED, !automated);
    glfwWindowHint(GLFW_FOCUS_ON_SHOW, !automated);
    if (automated)
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    window = glfwCreateWindow(width, height, "Fluid Simulation Lab  /  Vulkan", nullptr, nullptr);
    if (!window)
        throw std::runtime_error("Window creation failed");
    glfwSetWindowSizeLimits(window, 810, 560, GLFW_DONT_CARE, GLFW_DONT_CARE);
    uint32_t n = 0;
    auto req = glfwGetRequiredInstanceExtensions(&n);
    if (!req)
        throw std::runtime_error("No Vulkan surface extensions");
    std::vector<const char*> extensions(req, req + n);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "FluidLab";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    const char* layer = "VK_LAYER_KHRONOS_validation";
    VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT features{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
    if (validation) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
        features.pEnabledValidationFeatures = &sync;
        features.enabledValidationFeatureCount = 1;
        ci.pNext = &features;
    }
    ci.enabledExtensionCount = uint32_t(extensions.size());
    ci.ppEnabledExtensionNames = extensions.data();
    check(vkCreateInstance(&ci, nullptr, &instance));
    if (validation) {
        VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        debug.messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
        debug.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debug.pfnUserCallback = debugMessage;
        debug.pUserData = this;
        check(reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(
            instance, "vkCreateDebugUtilsMessengerEXT"))(instance, &debug, nullptr, &messenger));
    }
    check(glfwCreateWindowSurface(instance, window, nullptr, &surface));
    check(vkEnumeratePhysicalDevices(instance, &n, nullptr));
    std::vector<VkPhysicalDevice> devices(n);
    check(vkEnumeratePhysicalDevices(instance, &n, devices.data()));
    for (auto d : devices) {
        VkPhysicalDeviceProperties pr;
        vkGetPhysicalDeviceProperties(d, &pr);
        VkPhysicalDeviceVulkan13Features support{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 base{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &support};
        vkGetPhysicalDeviceFeatures2(d, &base);
        if (pr.apiVersion < VK_API_VERSION_1_3 || !support.dynamicRendering || !support.maintenance4 ||
            !base.features.shaderStorageImageExtendedFormats ||
            pr.limits.maxPerStageDescriptorStorageImages < FireFieldCount)
            continue;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, nullptr);
        std::vector<VkQueueFamilyProperties> q(n);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &n, q.data());
        for (uint32_t i = 0; i < n; i++) {
            VkBool32 present{};
            check(vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface, &present));
            constexpr auto flags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if (present && (q[i].queueFlags & flags) == flags && q[i].timestampValidBits == 64) {
                physical = d;
                family = i;
                props = pr;
                break;
            }
        }
        if (physical && props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
            break;
    }
    if (!physical)
        throw std::runtime_error("No compatible Vulkan 1.3 graphics + compute device");
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, nullptr);
    std::vector<VkQueueFamilyProperties> families(n);
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, families.data());
    const float priorities[] = {1, 1};
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = std::min(2u, families[family].queueCount);
    qi.pQueuePriorities = priorities;
    VkPhysicalDeviceVulkan13Features enable{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    enable.dynamicRendering = enable.maintenance4 = VK_TRUE;
    VkPhysicalDeviceFeatures core{};
    core.shaderStorageImageExtendedFormats = VK_TRUE;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &enable};
    std::vector<const char*> deviceExt{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, nullptr));
    std::vector<VkExtensionProperties> available(n);
    check(vkEnumerateDeviceExtensionProperties(physical, nullptr, &n, available.data()));
    auto has = [&](std::string_view name) {
        return std::any_of(available.begin(), available.end(),
                           [&](const auto& ext) { return name == ext.extensionName; });
    };
    budget = has(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (budget)
        deviceExt.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    VkPhysicalDeviceRayQueryFeaturesKHR ray{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR accel{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &ray};
    VkPhysicalDeviceVulkan12Features support12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &accel};
    VkPhysicalDeviceFeatures2 base{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &support12};
    vkGetPhysicalDeviceFeatures2(physical, &base);
    VkPhysicalDeviceVulkan12Features features12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    enable.pNext = &features12;
    features12.timelineSemaphore = timeline = support12.timelineSemaphore;
    rayQuery = ray.rayQuery && accel.accelerationStructure && support12.bufferDeviceAddress &&
               has(VK_KHR_RAY_QUERY_EXTENSION_NAME) && has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) &&
               has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    if (rayQuery) {
        deviceExt.insert(deviceExt.end(),
                         {VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
                          VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME});
        features12.bufferDeviceAddress = VK_TRUE;
        accel = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &ray};
        accel.accelerationStructure = VK_TRUE;
        features12.pNext = &accel;
    }
    di.enabledExtensionCount = uint32_t(deviceExt.size());
    di.ppEnabledExtensionNames = deviceExt.data();
    di.pEnabledFeatures = &core;
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    check(vkCreateDevice(physical, &di, nullptr, &device));
    vkGetDeviceQueue(device, family, 0, &queue);
    if (qi.queueCount > 1)
        vkGetDeviceQueue(device, family, 1, &background);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.queueFamilyIndex = family;
    check(vkCreateCommandPool(device, &pi, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device, &ai, &cmd));
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(vkCreateSemaphore(device, &si, nullptr, &acquired));
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    check(vkCreateFence(device, &fi, nullptr, &fence));
    VkQueryPoolCreateInfo ti{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    ti.queryCount = Stages + 2;
    ti.queryType = VK_QUERY_TYPE_TIMESTAMP;
    check(vkCreateQueryPool(device, &ti, nullptr, &queries));
    constexpr VkFormat formats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
    format =
        ImGui_ImplVulkanH_SelectSurfaceFormat(physical, surface, formats, 2, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            .format;
    if (format != formats[0] && format != formats[1])
        throw std::runtime_error("Requires RGBA8/BGRA8 surface");
    constexpr VkPresentModeKHR modes[] = {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR,
                                          VK_PRESENT_MODE_FIFO_KHR};
    presentMode =
        vsync ? VK_PRESENT_MODE_FIFO_KHR : ImGui_ImplVulkanH_SelectPresentMode(physical, surface, modes, 3);
    recreate();
    std::cout << props.deviceName << " | " << size.width << "x" << size.height << " | presentMode "
              << presentMode << " | validation " << validation << std::endl;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    initStyle();
    ImGui_ImplGlfw_InitForVulkan(window, true);
    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = instance;
    info.PhysicalDevice = physical;
    info.Device = device;
    info.ApiVersion = VK_API_VERSION_1_3;
    info.QueueFamily = family;
    info.Queue = queue;
    info.DescriptorPoolSize = 16;
    info.ImageCount = uint32_t(buffers.size());
    info.MinImageCount = 2;
    info.UseDynamicRendering = true;
    info.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    info.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    info.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format;
    info.CheckVkResultFn = check;
    if (!ImGui_ImplVulkan_Init(&info))
        throw std::runtime_error("ImGui initialization failed");
    gui = true;
}

uint32_t Gpu::memoryType(uint32_t mask, VkMemoryPropertyFlags flags) const {
    VkPhysicalDeviceMemoryProperties memory;
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    for (uint32_t i = 0; i < memory.memoryTypeCount; i++)
        if ((mask & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags)
            return i;
    throw std::runtime_error("Incompatible Vulkan memory type");
}
VkImageView Gpu::makeView(VkImage image, VkFormat fmt, bool volume) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = image;
    vi.viewType = volume ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageView view;
    check(vkCreateImageView(device, &vi, nullptr, &view));
    return view;
}
void Gpu::releaseSwap() {
    for (auto v : views)
        vkDestroyImageView(device, v, nullptr);
    for (auto s : ready)
        vkDestroySemaphore(device, s, nullptr);
    views.clear();
    ready.clear();
    vkDestroySwapchainKHR(device, swap, nullptr);
    swap = {};
}
void Gpu::recreate() {
    check(vkDeviceWaitIdle(device));
    releaseSwap();
    VkSurfaceCapabilitiesKHR caps;
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps));
    size = caps.currentExtent;
    if (size.width == UINT32_MAX) {
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        size = {uint32_t(w), uint32_t(h)};
    }
    VkSwapchainCreateInfoKHR sc{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sc.surface = surface;
    sc.imageFormat = format;
    sc.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    sc.minImageCount = std::max(3u, caps.minImageCount);
    if (caps.maxImageCount)
        sc.minImageCount = std::min(sc.minImageCount, caps.maxImageCount);
    sc.imageExtent = size;
    sc.imageArrayLayers = 1;
    sc.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    sc.preTransform = caps.currentTransform;
    sc.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sc.presentMode = presentMode;
    sc.clipped = VK_FALSE;
    check(vkCreateSwapchainKHR(device, &sc, nullptr, &swap));
    uint32_t count;
    check(vkGetSwapchainImagesKHR(device, swap, &count, nullptr));
    buffers.resize(count);
    check(vkGetSwapchainImagesKHR(device, swap, &count, buffers.data()));
    ready.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        views.push_back(makeView(buffers[i], format));
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(vkCreateSemaphore(device, &si, nullptr, &ready[i]));
    }
    resize = false;
}
void Gpu::wait() {
    check(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX));
    if (timing) {
        uint64_t ticks[Stages + 2];
        const int first = graphicsOnly ? int(Stages) : 0;
        check(vkGetQueryPoolResults(device, queries, first, Stages + 2 - first,
                                    sizeof ticks - first * sizeof(uint64_t), ticks + first, sizeof(uint64_t),
                                    VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        for (int i = first; i <= Stages; i++)
            (i == Stages ? drawMs : ms[i]) =
                double(ticks[i + 1] - ticks[i]) * props.limits.timestampPeriod * 1e-6;
        timing = false;
    }
}
void Gpu::stamp(int slot) { vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries, slot); }
bool Gpu::begin() {
    wait();
    int w, h;
    glfwGetFramebufferSize(window, &w, &h);
    if (w <= 0 || h <= 0) {
        glfwWaitEventsTimeout(.1);
        return false;
    }
    if (resize || int(size.width) != w || int(size.height) != h)
        recreate();
    auto r = vkAcquireNextImageKHR(device, swap, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        resize = true;
        return false;
    }
    if (r == VK_SUBOPTIMAL_KHR)
        resize = true;
    else
        check(r);
    check(vkResetCommandPool(device, pool, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    check(vkBeginCommandBuffer(cmd, &bi));
    vkCmdResetQueryPool(cmd, queries, 0, Stages + 2);
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();

    return true;
}

static void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = from;
    b.newLayout = to;
    b.image = image;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
                         nullptr, 0, nullptr, 1, &b);
}

// Waiting for completion protects buffer reuse. The transfer also needs
// a dependency to the host domain, even for HOST_COHERENT allocations.
void makeReadbackVisible(VkCommandBuffer cmd) {
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier,
                         0, nullptr, 0, nullptr);
}

// Readback is allocated only for requested captures and numerical tests.
struct Readback {
    Gpu& gpu;
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    size_t bytes{};
    void copy(VkImage image, VkImageLayout layout, uint32_t w, uint32_t h, uint32_t stride, uint32_t depth = 1,
              VkBuffer source = VK_NULL_HANDLE) {
        bytes = size_t(w) * h * depth * stride;
        VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        ci.size = bytes;
        ci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vkCreateBuffer(gpu.device, &ci, nullptr, &buffer));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(gpu.device, buffer, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = gpu.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkAllocateMemory(gpu.device, &ai, nullptr, &memory));
        check(vkBindBufferMemory(gpu.device, buffer, memory, 0));
        if (source) {
            VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(gpu.cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 1, &barrier, 0, nullptr, 0, nullptr);
            VkBufferCopy copyRegion{0, 0, bytes};
            vkCmdCopyBuffer(gpu.cmd, source, buffer, 1, &copyRegion);
            makeReadbackVisible(gpu.cmd);
            return;
        }
        transition(gpu.cmd, image, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {w, h, depth};
        vkCmdCopyImageToBuffer(gpu.cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
        makeReadbackVisible(gpu.cmd);
        transition(gpu.cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout);
    }
    std::vector<unsigned char> fetch() {
        void* mapped{};
        check(vkMapMemory(gpu.device, memory, 0, bytes, 0, &mapped));
        auto p = static_cast<unsigned char*>(mapped);
        std::vector<unsigned char> data(p, p + bytes);
        vkUnmapMemory(gpu.device, memory);
        return data;
    }
    ~Readback() {
        if (buffer)
            vkDestroyBuffer(gpu.device, buffer, nullptr);
        if (memory)
            vkFreeMemory(gpu.device, memory, nullptr);
    }
};
std::vector<unsigned char> Gpu::read(VkImage image, VkImageLayout layout, uint32_t w, uint32_t h,
                                     uint32_t bytes, uint32_t depth, VkBuffer source) {
    wait();
    check(vkResetCommandPool(device, pool, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    check(vkBeginCommandBuffer(cmd, &bi));
    Readback rb{*this};
    rb.copy(image, layout, w, h, bytes, depth, source);
    check(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    check(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
    check(vkQueueWaitIdle(queue));
    return rb.fetch();
}
void Gpu::finish(const fs::path& screenshot, VkSemaphore completion, uint64_t serial) {
    graphicsOnly = completion != VK_NULL_HANDLE;
    if (graphicsOnly)
        stamp(Stages);
    ImGui::Render();
    auto image = buffers[index];
    transition(cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    attachment.imageView = views[index];
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.clearValue.color = {{.025f, .035f, .05f, 1}};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent = size;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &attachment;
    vkCmdBeginRendering(cmd, &ri);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
    vkCmdEndRendering(cmd);
    stamp(Stages + 1);
    Readback rb{*this};
    if (!screenshot.empty())
        rb.copy(image, attachment.imageLayout, size.width, size.height, 4);
    transition(cmd, image, attachment.imageLayout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    check(vkEndCommandBuffer(cmd));
    check(vkResetFences(device, 1, &fence));
    const VkSemaphore waits[] = {acquired, completion};
    const VkPipelineStageFlags stages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                           VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT};
    const uint64_t values[] = {0, serial};
    VkTimelineSemaphoreSubmitInfo time{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    time.waitSemaphoreValueCount = 2;
    time.pWaitSemaphoreValues = values;
    time.signalSemaphoreValueCount = 1;
    time.pSignalSemaphoreValues = values;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    if (completion)
        si.pNext = &time;
    si.waitSemaphoreCount = completion ? 2 : 1;
    si.pWaitSemaphores = waits;
    si.pWaitDstStageMask = stages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &ready[index];
    check(vkQueueSubmit(queue, 1, &si, fence));
    timing = true;
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &ready[index];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swap;
    pi.pImageIndices = &index;
    auto r = vkQueuePresentKHR(queue, &pi);
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
        resize = true;
    else
        check(r);
    if (!screenshot.empty()) {
        wait();
        auto pixels = rb.fetch();
        std::ofstream file(screenshot, std::ios::binary);
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file << "P6\n" << size.width << " " << size.height << "\n255\n";
        for (size_t i = 0; i < pixels.size(); i += 4) {
            if (format == VK_FORMAT_B8G8R8A8_UNORM)
                std::swap(pixels[i], pixels[i + 2]);
            size_t dst = i / 4 * 3;
            for (int j = 0; j < 3; j++)
                pixels[dst + j] = pixels[i + j];
        }
        file.write(reinterpret_cast<char*>(pixels.data()), std::streamsize(pixels.size() / 4 * 3));
    }
}

Gpu::~Gpu() {
    if (device) {
        vkDeviceWaitIdle(device);
        if (gui) {
            ImGui_ImplVulkan_Shutdown();
            ImGui_ImplGlfw_Shutdown();
            ImGui::DestroyContext();
        }
        releaseSwap();
        for (auto buffer : {bins, front, thickness}) {
            vkDestroyBuffer(device, buffer.handle, nullptr);
            vkFreeMemory(device, buffer.memory, nullptr);
        }
        vkDestroyQueryPool(device, queries, nullptr);
        vkDestroyFence(device, fence, nullptr);
        vkDestroySemaphore(device, acquired, nullptr);
        vkDestroyCommandPool(device, pool, nullptr);
        vkDestroyDevice(device, nullptr);
    }
    if (surface)
        vkDestroySurfaceKHR(instance, surface, nullptr);
    if (messenger)
        reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"))(instance, messenger, nullptr);
    if (instance)
        vkDestroyInstance(instance, nullptr);
    if (window)
        glfwDestroyWindow(window);
    glfwTerminate();
}
