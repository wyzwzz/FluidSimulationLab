#include "studio.hpp"
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <fstream>
#include <cstring>
#include <limits>

namespace studio {
namespace {
constexpr VkMemoryPropertyFlags hostFlags =
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
constexpr VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr auto compute = VK_PIPELINE_BIND_POINT_COMPUTE;
constexpr auto all = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
template <class T> T function(VkDevice dev, const char* name) {
    auto p = reinterpret_cast<T>(vkGetDeviceProcAddr(dev, name));
    if (!p)
        throw std::runtime_error(std::string("Missing Vulkan extension function ") + name);
    return p;
}
#define EXT(name) function<PFN_##name>(dev, #name)
constexpr auto rgba8 = VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto rgba16f = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr auto rgba32f = VK_FORMAT_R32G32B32A32_SFLOAT;
constexpr auto rg32f = VK_FORMAT_R32G32_SFLOAT;
constexpr auto rg16f = VK_FORMAT_R16G16_SFLOAT;
constexpr auto r32f = VK_FORMAT_R32_SFLOAT;
constexpr auto r32ui = VK_FORMAT_R32_UINT;
constexpr auto r16f = VK_FORMAT_R16_SFLOAT;
} // namespace
Device::Device(Gpu& g, fs::path root, bool software)
    : gpu(g), dev(g.device), shaders(std::move(root)), rt(g.rayQuery && !software) {
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.queueFamilyIndex = g.family;
    check(vkCreateCommandPool(dev, &pi, nullptr, &immediatePool));
    VkCommandBufferAllocateInfo ci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ci.commandPool = immediatePool;
    ci.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(dev, &ci, &immediate));
    VkPipelineCacheCreateInfo pc{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    check(vkCreatePipelineCache(dev, &pc, nullptr, &cache));
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.minFilter = si.magFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(dev, &si, nullptr, &clamp));
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    check(vkCreateSampler(dev, &si, nullptr, &repeat));
}
void Device::wait() { check(vkDeviceWaitIdle(dev)); }
void Device::beginUpload() {
    check(vkResetCommandPool(dev, immediatePool, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(immediate, &begin));
}
void Device::flush() {
    check(vkEndCommandBuffer(immediate));
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.commandBufferCount = 1;
    info.pCommandBuffers = &immediate;
    check(vkQueueSubmit(workQueue, 1, &info, VK_NULL_HANDLE));
    check(vkQueueWaitIdle(workQueue));
}
Buffer Device::buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, bool host) {
    Buffer b{};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    b.bytes = info.size = std::max<VkDeviceSize>(bytes, 16);
    info.usage = usage;
    check(vkCreateBuffer(dev, &info, nullptr, &b.handle));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, b.handle, &req);
    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT)
        mi.pNext = &flags;
    mi.memoryTypeIndex =
        gpu.memoryType(req.memoryTypeBits, host ? hostFlags : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    mi.allocationSize = req.size;
    try {
        check(vkAllocateMemory(dev, &mi, nullptr, &b.memory));
        check(vkBindBufferMemory(dev, b.handle, b.memory, 0));
        if (host)
            check(vkMapMemory(dev, b.memory, 0, bytes, 0, &b.mapped));
    } catch (...) {
        destroy(b);
        throw;
    }
    return b;
}
void Device::destroy(Buffer& b) {
    if (b.mapped)
        vkUnmapMemory(dev, b.memory);
    vkDestroyBuffer(dev, b.handle, nullptr);
    vkFreeMemory(dev, b.memory, nullptr);
    b = {};
}
uint64_t Device::address(Buffer b) const {
    VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    info.buffer = b.handle;
    return vkGetBufferDeviceAddress(dev, &info);
}
void Device::upload(Slot slot, const void* data, size_t bytes) {
    if (bytes == 0)
        return;
    auto staging = buffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    std::memcpy(staging.mapped, data, bytes);
    beginUpload();
    cmd = immediate;
    if (buffers[slot].handle) {
        VkBufferCopy copy{0, 0, bytes};
        vkCmdCopyBuffer(cmd, staging.handle, buffers[slot].handle, 1, &copy);
    } else {
        auto& t = images[slot];
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image = t.image.handle;
        b.subresourceRange = range;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, all, all, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy copy{};
        copy.imageExtent = t.size;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        vkCmdCopyBufferToImage(cmd, staging.handle, b.image, b.newLayout, 1, &copy);
        std::swap(b.oldLayout, b.newLayout);
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
        vkCmdPipelineBarrier(cmd, all, all, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    sync();
    flush();
    destroy(staging);
}
std::vector<uint8_t> Device::read(Slot slot, size_t bytes, VkDeviceSize offset) {
    auto& src = buffers.at(slot);
    if (!src.handle || offset + bytes > src.bytes || !bytes)
        throw std::runtime_error("Invalid studio readback");
    wait();
    auto dst = buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    beginUpload();
    cmd = immediate;
    sync();
    VkBufferCopy copy{offset, 0, bytes};
    vkCmdCopyBuffer(cmd, src.handle, dst.handle, 1, &copy);
    makeReadbackVisible(cmd);
    flush();
    std::vector<uint8_t> data(bytes);
    std::memcpy(data.data(), dst.mapped, bytes);
    destroy(dst);
    return data;
}
void Device::sync() {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, all, all, 0, 1, &b, 0, nullptr, 0, nullptr);
}
void Device::clear(Slot slot, uint value) {
    VkClearColorValue c{};
    c.uint32[0] = value;
    vkCmdClearColorImage(cmd, images[slot].image.handle, VK_IMAGE_LAYOUT_GENERAL, &c, 1, &range);
}
void Device::fill(Slot slot, uint value, VkDeviceSize offset, VkDeviceSize bytes) {
    vkCmdFillBuffer(cmd, buffers[slot].handle, offset, bytes, value);
}
void Device::bind(const Frame& u) {
    // Update on the device timeline so the CPU can prepare the next
    // frame while all consumers of the previous parameters are in flight.
    sync();
    vkCmdUpdateBuffer(cmd, buffers[uniforms].handle, 0, sizeof u, &u);
    sync();
    vkCmdBindDescriptorSets(cmd, compute, layout, 0, 1, &set, 0, nullptr);
}
void Device::swapParticles() {
    std::swap(set, alternate);
    std::swap(buffers[particles], buffers[sortedParticles]);
    vkCmdBindDescriptorSets(cmd, compute, layout, 0, 1, &set, 0, nullptr);
}
VkPipeline Device::pipeline(std::string_view name) {
    auto found = kernels.find(name);
    if (found != kernels.end())
        return found->second;
    std::ifstream in(shaders / (std::string(name) + ".spv"), std::ios::binary | std::ios::ate);
    auto size = in.tellg();
    if (size <= 0 || size_t(size) % 4)
        throw std::runtime_error("Missing SPIR-V module " + std::string(name));
    std::vector<uint> code(size_t(size) / 4);
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(code.data()), size))
        throw std::runtime_error("Incomplete shader");
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = size_t(size);
    mi.pCode = code.data();
    VkShaderModule module;
    check(vkCreateShaderModule(dev, &mi, nullptr, &module));
    VkComputePipelineCreateInfo pi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pi.layout = layout;
    pi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    pi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pi.stage.module = module;
    pi.stage.pName = "main";
    VkPipeline result{};
    auto status = vkCreateComputePipelines(dev, cache, 1, &pi, nullptr, &result);
    vkDestroyShaderModule(dev, module, nullptr);
    check(status);
    kernels.emplace(name, result);
    return result;
}
void Device::run(std::string_view kernel, ivec3 dispatch, Push push, bool useRT) {
    vkCmdBindPipeline(cmd, compute, useRT && rt ? pipeline(std::string(kernel) + "RT") : pipeline(kernel));
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vkCmdDispatch(cmd, dispatch.x, dispatch.y, dispatch.z);
    sync();
}
void Device::indirect(std::string_view kernel, Slot slot, uint offset, Push push) {
    vkCmdBindPipeline(cmd, compute, pipeline(kernel));
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, &push);
    vkCmdDispatchIndirect(cmd, buffers[slot].handle, offset);
    sync();
}
// The first three float4s of Triangle are positions. An index stream skips
// the normals and UVs so that the ray query and software BVH share geometry.
void Device::buildAS(const World& world) {
    VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &asProps};
    vkGetPhysicalDeviceProperties2(gpu.physical, &props);
    auto align = VkDeviceSize(asProps.minAccelerationStructureScratchOffsetAlignment);
    constexpr auto inputUsage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                                VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    auto build = [&](Acceleration& dst, VkAccelerationStructureTypeKHR type,
                     const VkAccelerationStructureGeometryKHR& geometry, uint count) {
        VkAccelerationStructureBuildGeometryInfoKHR info{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = type;
        info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        info.geometryCount = 1;
        info.pGeometries = &geometry;
        VkAccelerationStructureBuildSizesInfoKHR sizes{
            VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        EXT(vkGetAccelerationStructureBuildSizesKHR)(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                     &info, &count, &sizes);
        dst.storage =
            buffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                                                        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR);
        allocated += dst.storage.bytes;
        VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        ci.buffer = dst.storage.handle;
        ci.size = sizes.accelerationStructureSize;
        ci.type = type;
        check(EXT(vkCreateAccelerationStructureKHR)(dev, &ci, nullptr, &dst.handle));
        Buffer scratch = buffer(sizes.buildScratchSize + align,
                                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        info.dstAccelerationStructure = dst.handle;
        info.scratchData.deviceAddress = (address(scratch) + align - 1) & ~(align - 1);
        VkAccelerationStructureBuildRangeInfoKHR r{count, 0, 0, 0};
        auto ranges = &r;
        beginUpload();
        cmd = immediate;
        sync();
        EXT(vkCmdBuildAccelerationStructuresKHR)(cmd, 1, &info, &ranges);
        sync();
        flush();
        destroy(scratch);
    };
    auto count = uint(world.triangles.size());
    if (!count || count > asProps.maxPrimitiveCount)
        throw std::runtime_error("Invalid acceleration structure size");
    Buffer indices = buffer(count * 3ull * sizeof(uint), inputUsage, true);
    static_assert(sizeof(Triangle) == 7 * sizeof(vec4));
    for (uint i = 0; i < count * 3; i++)
        static_cast<uint*>(indices.mapped)[i] = 7 * (i / 3) + i % 3;
    VkAccelerationStructureGeometryKHR g{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    auto& geo = g.geometry.triangles;
    geo = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    geo.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    geo.vertexData.deviceAddress = address(buffers[triangles]);
    geo.vertexStride = sizeof(vec4);
    geo.maxVertex = count * 7 - 5;
    geo.indexType = VK_INDEX_TYPE_UINT32;
    geo.indexData.deviceAddress = address(indices);
    build(blas, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, g, count);
    destroy(indices);
    VkAccelerationStructureDeviceAddressInfoKHR ai{
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    ai.accelerationStructure = blas.handle;
    VkAccelerationStructureInstanceKHR instance{};
    for (int i = 0; i < 3; i++)
        instance.transform.matrix[i][i] = 1;
    instance.mask = 255;
    instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
    instance.accelerationStructureReference = EXT(vkGetAccelerationStructureDeviceAddressKHR)(dev, &ai);
    Buffer instances = buffer(sizeof(instance), inputUsage, true);
    std::memcpy(instances.mapped, &instance, sizeof(instance));
    g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    g.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
    g.geometry.instances.data.deviceAddress = address(instances);
    build(tlas, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, g, 1);
    destroy(instances);
}
void Device::prepare(const Layout& cfg, const World& world) {
    release();
    config = cfg;
    const auto [W, H, gridScale, particleCount, gasSize, water, gas] = cfg;
    const int skyW = world.skyW, skyH = world.skyH, atlasW = world.atlasW, atlasH = world.atlasH;
    const auto tris = world.triangles.size(), tree = world.nodes.size(), mats = world.materials.size();
    const int unit = water ? (gridScale == 2 ? (particleCount > 4194304 ? 4 : 3) : 2) : gas ? 2 : 0;
    const int LX = unit ? 48 * unit : 4, LY = unit ? 40 * unit : 4, LZ = unit ? 32 * unit : 4;
    const size_t cells = size_t(LX) * LY * LZ;
    const size_t tileBytes = 4 * (cells / 64) * (1 + STUDIO_TILE_CAPACITY);
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    std::map<VkDescriptorType, uint> poolSizes;
    const int SX = water ? LX * 2 : 1, SY = water ? LY * 2 : 1, SZ = water ? LZ * 2 : 1;
    const size_t surfaceCells = size_t(SX) * SY * SZ;
    const size_t pageCount = size_t(gasSize / 8) * (gasSize / 8) * (gasSize / 8);
    const int extent = gas ? atlasSide(gasSize) * 10 : 1;
    const size_t maxVertices = gridScale == 2 ? (particleCount > 4194304 ? 14000000 : 8000000) : 3600000;
    // Compute a lower bound from exactly the same table as allocation.
    // Image padding, acceleration structures and driver allocations are
    // measured independently once the device has actually bound them.
    const auto& limits = gpu.props.limits;
    uint64_t need = water ? uint64_t(W) * H * 4 : 0;
    uint storageImages = 0, storageBuffers = 0, samplers = 0;
    auto countImage = [&](VkFormat format, int w, int h, int d) {
        uint size = format == rgba32f ? 16 : format == rgba16f || format == rg32f ? 8 : format == r16f ? 2 : 4;
        need += uint64_t(w) * h * d * size;
        storageImages++;
        uint extentLimit = d > 1 ? limits.maxImageDimension3D : limits.maxImageDimension2D;
        if (uint(std::max({w, h, d})) > extentLimit)
            throw CapacityError("Image exceeds Vulkan extent limit");
    };
    auto countBuffer = [&](uint64_t size) {
        if (size > limits.maxStorageBufferRange)
            throw CapacityError("Storage buffer exceeds maxStorageBufferRange");
        need += size;
        storageBuffers++;
    };
#define IMG2(i, n, f, x, y) countImage(f, x, y, 1);
#define IMG3(i, n, f, x, y, z) countImage(f, x, y, z);
#define BUF(i, n, t, bytes) countBuffer(bytes);
#define SAMP2(i, n, src) ++samplers;
#define SAMP3 SAMP2
#include "slots.inc"
#undef IMG2
#undef IMG3
#undef BUF
#undef SAMP2
#undef SAMP3
    if (storageImages >
            std::min(limits.maxPerStageDescriptorStorageImages, limits.maxDescriptorSetStorageImages) ||
        storageBuffers >
            std::min(limits.maxPerStageDescriptorStorageBuffers, limits.maxDescriptorSetStorageBuffers) ||
        samplers > std::min({limits.maxPerStageDescriptorSamplers, limits.maxPerStageDescriptorSampledImages,
                             limits.maxDescriptorSetSamplers, limits.maxDescriptorSetSampledImages}) ||
        storageImages + storageBuffers + samplers + uint(rt) + 1 > limits.maxPerStageResources ||
        limits.maxComputeWorkGroupInvocations < 256 || limits.maxComputeWorkGroupSize[0] < 256) {
        throw std::runtime_error(
            "Insufficient Studio compute or descriptor limits. Classic --coupled remains available.");
    }
    VkPhysicalDeviceMemoryBudgetPropertiesEXT report{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    if (gpu.budget)
        props.pNext = &report;
    vkGetPhysicalDeviceMemoryProperties2(gpu.physical, &props);
    uint64_t freeBytes = 0;
    for (uint i = 0; i < props.memoryProperties.memoryHeapCount; i++) {
        auto heap = props.memoryProperties.memoryHeaps[i];
        if (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            if (gpu.budget)
                freeBytes += report.heapBudget[i] - std::min(report.heapUsage[i], report.heapBudget[i]);
            else
                freeBytes += heap.size;
        }
    }
    if (need > freeBytes)
        throw CapacityError("Requested at least " + std::to_string(need >> 20) + " MiB, available " +
                            std::to_string(freeBytes >> 20) + " MiB. Reduce particles or gas grid.");
    auto slot = [&](uint binding, VkDescriptorType type) {
        VkShaderStageFlags stages = VK_SHADER_STAGE_COMPUTE_BIT;
        if (binding == meshVerts || binding == uniforms)
            stages |= VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings.push_back({binding, type, 1, stages, nullptr});
        ++poolSizes[type];
    };
    auto img = [&](Slot s, VkFormat format, int w, int h, int d, bool volume) {
        auto& t = images[s];
        t.format = format;
        t.size = {uint(w), uint(h), uint(d)};
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        info.extent = t.size;
        info.format = format;
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (s == waterHit)
            info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        check(vkCreateImage(dev, &info, nullptr, &t.image.handle));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(dev, t.image.handle, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = gpu.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        allocated += req.size;
        check(vkAllocateMemory(dev, &ai, nullptr, &t.image.memory));
        check(vkBindImageMemory(dev, t.image.handle, t.image.memory, 0));
        t.image.view = gpu.makeView(t.image.handle, format, volume);
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image = t.image.handle;
        b.subresourceRange = range;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, all, all, 0, 0, nullptr, 0, nullptr, 1, &b);
        clear(s);
        slot(s, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    };
    auto store = [&](Slot s, size_t bytes) {
        VkBufferUsageFlags flags = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        if (rt && s == triangles)
            flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                     VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
        buffers[s] = buffer(bytes, flags);
        allocated += buffers[s].bytes;
        fill(s);
        slot(s, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    };
    std::array<Slot, NumSlots> sampled{};
    auto tex = [&](Slot binding, Slot source) {
        sampled[binding] = source;
        slot(binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    };
    slot(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    buffers[uniforms] =
        buffer(sizeof(Frame), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    beginUpload();
    cmd = immediate;
#define IMG2(i, n, f, x, y) img(n, f, x, y, 1, false);
#define IMG3(i, n, f, x, y, z) img(n, f, x, y, z, true);
#define BUF(i, n, t, bytes) store(n, bytes);
#define SAMP2(i, n, src) tex(n, src);
#define SAMP3 SAMP2
#include "slots.inc"
#undef IMG2
#undef IMG3
#undef BUF
#undef SAMP2
#undef SAMP3
    sync();
    flush();
    auto lookup = buildMcTable();
    upload(mcTable, lookup.data(), sizeof lookup);
    upload(triangles, world.triangles.data(), buffers[triangles].bytes);
    upload(nodes, world.nodes.data(), buffers[nodes].bytes);
    upload(materials, world.materials.data(), buffers[materials].bytes);
    upload(skyMap, world.sky.data(), world.sky.size() * sizeof(vec4));
    upload(albedoMap, world.atlas.data(), world.atlas.size());
    upload(blueMap, world.blue.data(), world.blue.size());
    if (rt) {
        buildAS(world);
        slot(120, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR);
    }
    // slots.inc and the ray query mode stay fixed for the life of this Device.
    // Keep both layouts alive alongside the pipelines that use them.
    if (!setLayout) {
        VkDescriptorSetLayoutCreateInfo bi{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        bi.bindingCount = uint(bindings.size());
        bi.pBindings = bindings.data();
        check(vkCreateDescriptorSetLayout(dev, &bi, nullptr, &setLayout));
        VkPushConstantRange pushes{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount = 1;
        li.pSetLayouts = &setLayout;
        li.pushConstantRangeCount = 1;
        li.pPushConstantRanges = &pushes;
        check(vkCreatePipelineLayout(dev, &li, nullptr, &layout));
    }
    std::vector<VkDescriptorPoolSize> sizes;
    const uint sets = water && gridScale == 2 ? 2u : 1u;
    for (auto [type, count] : poolSizes)
        sizes.push_back({type, count * sets});
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = sets;
    pi.poolSizeCount = uint(sizes.size());
    pi.pPoolSizes = sizes.data();
    check(vkCreateDescriptorPool(dev, &pi, nullptr, &descriptorPool));
    VkDescriptorSetAllocateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    si.descriptorPool = descriptorPool;
    si.descriptorSetCount = 1;
    si.pSetLayouts = &setLayout;
    for (uint index = 0; index < sets; index++) {
        VkDescriptorSet& destination = index ? alternate : set;
        check(vkAllocateDescriptorSets(dev, &si, &destination));
        for (auto b : bindings) {
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = destination;
            w.dstBinding = b.binding;
            w.descriptorType = b.descriptorType;
            w.descriptorCount = 1;
            VkDescriptorBufferInfo bufferInfo{};
            VkDescriptorImageInfo ii{};
            VkWriteDescriptorSetAccelerationStructureKHR ai{
                VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
            if (b.descriptorType == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
                ai.accelerationStructureCount = 1;
                ai.pAccelerationStructures = &tlas.handle;
                w.pNext = &ai;
            } else if (buffers[b.binding].handle) {
                auto source = b.binding;
                if (index && source == particles)
                    source = sortedParticles;
                else if (index && source == sortedParticles)
                    source = particles;
                bufferInfo = {buffers[source].handle, 0, VK_WHOLE_SIZE};
                w.pBufferInfo = &bufferInfo;
            } else {
                auto source =
                    b.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ? Slot(b.binding) : sampled[b.binding];
                ii = {(source == skyMap || source == filteredEnv) ? repeat : clamp, images[source].image.view,
                      VK_IMAGE_LAYOUT_GENERAL};
                w.pImageInfo = &ii;
            }
            vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        }
    }
    if (water)
        makeRaster();
    for (int i = 0; i < 2; i++)
        output[i] =
            ImGui_ImplVulkan_AddTexture(clamp, images[i ? outB : outA].image.view, VK_IMAGE_LAYOUT_GENERAL);
    std::cout << "Studio RT " << rt << " | " << W << "x" << H << " | triangles " << tris
              << " | device allocations " << (allocated / 1048576.) << " MiB" << std::endl;
}
void Device::release() {
    vkDeviceWaitIdle(dev);
    for (auto& t : output) {
        if (t)
            ImGui_ImplVulkan_RemoveTexture(t);
        t = {};
    }
    vkDestroyImageView(dev, meshDepth.view, nullptr);
    vkDestroyImage(dev, meshDepth.handle, nullptr);
    vkFreeMemory(dev, meshDepth.memory, nullptr);
    meshDepth = {};
    vkDestroyDescriptorPool(dev, descriptorPool, nullptr);
    descriptorPool = {};
    set = {};
    alternate = {};
    for (auto* a : {&tlas, &blas}) {
        if (a->handle)
            EXT(vkDestroyAccelerationStructureKHR)(dev, a->handle, nullptr);
        destroy(a->storage);
        a->handle = {};
    }
    for (auto& t : images) {
        vkDestroyImageView(dev, t.image.view, nullptr);
        vkDestroyImage(dev, t.image.handle, nullptr);
        vkFreeMemory(dev, t.image.memory, nullptr);
        t = {};
    }
    for (auto& b : buffers)
        destroy(b);
    allocated = 0;
}
Device::~Device() {
    release();
    for (auto& [name, p] : kernels)
        vkDestroyPipeline(dev, p, nullptr);
    vkDestroyPipeline(dev, meshPipeline, nullptr);
    vkDestroyPipelineLayout(dev, layout, nullptr);
    vkDestroyDescriptorSetLayout(dev, setLayout, nullptr);
    vkDestroyPipelineCache(dev, cache, nullptr);
    vkDestroySampler(dev, clamp, nullptr);
    vkDestroySampler(dev, repeat, nullptr);
    vkDestroyCommandPool(dev, immediatePool, nullptr);
}
} // namespace studio
