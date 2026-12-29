#include "lab.hpp"
#include <imgui_impl_vulkan.h>
#include <algorithm>
#include <fstream>
#include <cstring>
#include <stdexcept>

namespace {
constexpr VkFormat formats[FieldCount] = {VK_FORMAT_R32G32_SFLOAT,       VK_FORMAT_R32G32_SFLOAT,
                                          VK_FORMAT_R32_SFLOAT,          VK_FORMAT_R32_SFLOAT,
                                          VK_FORMAT_R32_SFLOAT,          VK_FORMAT_R32_SFLOAT,
                                          VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                                          VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM};
constexpr VkFormat volumeFormats[FieldCount] = {VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                                                VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32_SFLOAT,
                                                VK_FORMAT_R32_SFLOAT,          VK_FORMAT_R32_SFLOAT,
                                                VK_FORMAT_R32G32_SFLOAT,       VK_FORMAT_R32G32_SFLOAT,
                                                VK_FORMAT_R32G32_SFLOAT,       VK_FORMAT_R8G8B8A8_UNORM};
constexpr VkFormat waterFormats[LiquidFields] = {VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                                                 VK_FORMAT_UNDEFINED, // Accum uses a buffer
                                                 VK_FORMAT_R32G32_SFLOAT,       VK_FORMAT_R32_SFLOAT,
                                                 VK_FORMAT_R32_SFLOAT,          VK_FORMAT_R32G32B32A32_SFLOAT,
                                                 VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_UNDEFINED,
                                                 VK_FORMAT_R8G8B8A8_UNORM,      VK_FORMAT_UNDEFINED,
                                                 VK_FORMAT_R32G32_SFLOAT,       VK_FORMAT_R32G32_SFLOAT};
constexpr Field sampled[] = {Velocity, Dye, Predictor};
constexpr int baseBindings = FieldCount + int(std::size(sampled));
constexpr Field fireImages[] = {Hdr, Glow, Hdr, Glow,
                                Hearth}; // HDR + glow storage/samplers and stationary heat
constexpr int fireBindings = baseBindings + int(std::size(fireImages));
constexpr int gasBegin = LiquidFields + 2;
constexpr int gasSamplers = PhaseFields + 2;
constexpr int maxBindings = gasSamplers + 2;
constexpr int filteredGas[] = {Atmosphere, Air};
static_assert(maxBindings >= fireBindings);
void allocateBuffer(Gpu& gpu, StorageBuffer& buffer, VkDeviceSize bytes) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    info.size = bytes;
    check(vkCreateBuffer(gpu.device, &info, nullptr, &buffer.handle));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(gpu.device, buffer.handle, &req);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = gpu.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkAllocateMemory(gpu.device, &alloc, nullptr, &buffer.memory));
    check(vkBindBufferMemory(gpu.device, buffer.handle, buffer.memory, 0));
}
void barrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, src, dst, 0, 1, &b, 0, nullptr, 0, nullptr);
}
VkPipeline compile(Gpu& gpu, VkPipelineLayout layout, const fs::path& file) {
    std::ifstream stream(file, std::ios::ate | std::ios::binary);
    auto bytes = stream.tellg();
    if (bytes <= 0 || size_t(bytes) % 4)
        throw std::runtime_error("Missing or invalid shader " + file.string());
    std::vector<uint32_t> code(size_t(bytes) / 4);
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(code.data()), bytes))
        throw std::runtime_error("SPIR-V read failed");
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = size_t(bytes);
    mi.pCode = code.data();
    VkShaderModule module;
    check(vkCreateShaderModule(gpu.device, &mi, nullptr, &module));
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.layout = layout;
    info.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    VkPipeline pipeline{};
    auto r = vkCreateComputePipelines(gpu.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(gpu.device, module, nullptr);
    check(r);
    return pipeline;
}
} // namespace
void Fluid::init(const fs::path& path) {
    auto device = gpu.device;
    if (coupled && gpu.props.limits.maxPerStageDescriptorStorageImages < PhaseFields - 3)
        throw std::runtime_error("Multiphase mode requires 19 compute storage images");
    auto bufferAt = [&](int i) -> StorageBuffer* {
        if (!water)
            return nullptr;
        if (i == Accum)
            return &gpu.bins;
        if (i == Front)
            return &gpu.front;
        if (i == Thickness)
            return &gpu.thickness;
        return nullptr;
    };
    const int imageCount = coupled ? int(PhaseFields)
                           : water ? int(LiquidFields)
                           : fire  ? FireFieldCount
                                   : FieldCount;
    const bool skipEmpty = coupled || (volume && !water);
    const int regularBindings = coupled ? maxBindings
                                : water ? imageCount + 2
                                : fire  ? fireBindings
                                        : baseBindings;
    const int bindingCount = regularBindings + int(skipEmpty);
    for (int i = 0; i < imageCount; i++) {
        if (auto* buffer = bufferAt(i)) {
            // One list area reused by the grid (1024 entries per 4^3 tile)
            // and screen (2048 per 16^2 tile) after gather.
            constexpr size_t gridTiles = GridX * GridY * GridZ / 64;
            constexpr size_t screenTiles = N * N / 256;
            constexpr size_t counters = 8192;
            static_assert(gridTiles <= counters && screenTiles <= counters);
            constexpr size_t listWords = std::max(gridTiles * 1024, screenTiles * 2048);
            constexpr size_t binWords = GridX * GridY * GridZ * 8 + counters + listWords;
            if (!buffer->handle)
                allocateBuffer(gpu, *buffer, sizeof(uint32_t) * (i == Accum ? binWords : N * N));
            continue;
        }
        auto& img = fields[i];
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        bool spatial = water ? (i < Positions || i >= Atmosphere) : volume && (i < Output || i == Hearth);
        info.imageType = spatial ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        if (water) {
            info.format = i >= GasRhs       ? VK_FORMAT_R32_SFLOAT
                          : i >= Atmosphere ? VK_FORMAT_R32G32B32A32_SFLOAT
                                            : waterFormats[i];
            info.extent = spatial ? VkExtent3D{GridX, GridY, GridZ} : VkExtent3D{N, N, 1};
        } else {
            info.format = i >= Hdr ? VK_FORMAT_R16G16B16A16_SFLOAT : volume ? volumeFormats[i] : formats[i];
            if (i == Hearth)
                info.format = VK_FORMAT_R32_SFLOAT;
            if (fire && i >= Dye && i <= Corrected)
                info.format = VK_FORMAT_R32G32B32A32_SFLOAT;
            info.extent = spatial ? VkExtent3D{VolumeN, VolumeN, VolumeN} : VkExtent3D{N, N, 1};
            if (i == Glow)
                info.extent = {N / 4, N / 4, 1};
        }
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        check(vkCreateImage(device, &info, nullptr, &img.handle));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, img.handle, &req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = gpu.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkAllocateMemory(device, &alloc, nullptr, &img.memory));
        check(vkBindImageMemory(device, img.handle, img.memory, 0));
        img.view = gpu.makeView(img.handle, info.format, spatial);
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device, &si, nullptr, &sampler));
    texture = ImGui_ImplVulkan_AddTexture(sampler, fields[Output].view, VK_IMAGE_LAYOUT_GENERAL);
    VkDescriptorSetLayoutBinding b[maxBindings + 1]{};
    const auto isStorage = [&](int i) {
        return water ? i < int(LiquidFields) || (i >= gasBegin && i < gasSamplers)
                     : i < FieldCount || i == baseBindings + 4 || (i >= baseBindings && i < baseBindings + 2);
    };
    for (uint32_t i = 0; i < uint32_t(bindingCount); i++)
        b[i] = {i,
                bufferAt(i)    ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                : isStorage(i) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                               : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    if (skipEmpty)
        b[regularBindings] = {26, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT,
                              nullptr};
    VkDescriptorSetLayoutCreateInfo bi{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    bi.bindingCount = bindingCount;
    bi.pBindings = b;
    check(vkCreateDescriptorSetLayout(device, &bi, nullptr, &bindings));
    uint32_t bufferCount = water ? 3u : 0u;
    uint32_t setCount = water ? 2u : 4u;
    VkDescriptorPoolSize counts[] = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, setCount * (uint32_t(imageCount) - bufferCount)},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, setCount * uint32_t(bindingCount - imageCount)},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, setCount * bufferCount}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = setCount;
    pi.poolSizeCount = water ? 3 : 2;
    pi.pPoolSizes = counts;
    check(vkCreateDescriptorPool(device, &pi, nullptr, &pool));
    // Two independent flips: dye across frames and pressure across iterations.
    for (int d = 0; d < (water ? 1 : 2); d++)
        for (int p = 0; p < 2; p++) {
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = pool;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &bindings;
            auto& set = sets[d][p];
            check(vkAllocateDescriptorSets(device, &ai, &set));
            for (int i = 0; i < bindingCount; i++) {
                // Keep bindings 0..14 identical for the shared FLIP passes. Gas images follow the MAC samplers.
                int f = i;
                if (i == regularBindings)
                    f = coupled ? int(GasScratch) : int(Scratch);
                else if (coupled && i >= gasBegin)
                    f = i < gasSamplers ? i - 2 : filteredGas[i - gasSamplers];
                else if (water) {
                    if (i >= LiquidFields)
                        f = i - LiquidFields;
                } else if (i >= baseBindings)
                    f = fireImages[i - baseBindings];
                else if (i >= FieldCount)
                    f = sampled[i - FieldCount];
                if (p && (f == Pressure || f == Scratch))
                    f = Pressure + Scratch - f;
                if (p && (f == GasPressure || f == GasScratch))
                    f = GasPressure + GasScratch - f;
                if (d && (f == Dye || f == Corrected))
                    f = Dye + Corrected - f;
                VkDescriptorImageInfo ii{sampler, fields[f].view, VK_IMAGE_LAYOUT_GENERAL};
                VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                w.dstSet = set;
                w.dstBinding = b[i].binding;
                w.descriptorType = b[i].descriptorType;
                w.descriptorCount = 1;
                VkDescriptorBufferInfo biBuffer{};
                if (auto* buffer = bufferAt(i)) {
                    biBuffer = {buffer->handle, 0, VK_WHOLE_SIZE};
                    w.pBufferInfo = &biBuffer;
                } else
                    w.pImageInfo = &ii;
                vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
            }
        }
    VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Params)};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    li.setLayoutCount = 1;
    li.pSetLayouts = &bindings;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &range;
    check(vkCreatePipelineLayout(device, &li, nullptr, &layout));
    if (skipEmpty)
        occupancy = compile(gpu, layout,
                            path / (coupled ? "occupancy-PHASES.spv"
                                    : fire  ? "occupancy-FIRE.spv"
                                            : "occupancy-SMOKE.spv"));
    if (water) {
        const std::string prefix = coupled ? "phase-" : "water-";
        groupGrid = compile(gpu, layout, path / (prefix + "groupGrid.spv"));
        groupScreen = compile(gpu, layout, path / (prefix + "groupScreen.spv"));
    }
    if (coupled)
        for (int i = 0; i < GasPassCount; ++i)
            gasPasses[i] = compile(gpu, layout, path / ("phase-" + std::string(gasPassNames[i]) + ".spv"));
    for (int i = 0; i < Stages; i++) {
        if (water) {
            passes[i] = compile(
                gpu, layout, path / ((coupled ? "phase-" : "water-") + std::string(liquidNames[i]) + ".spv"));
            continue;
        }
        if (!fire && (i == React || i == Bloom || i == Composite))
            continue;
        if (!volume && i == Lighting)
            continue;
        auto prefix = fire ? "fire-" : volume ? "volume-" : "";
        passes[i] = compile(gpu, layout, path / (std::string(prefix) + stageNames[i] + ".spv"));
    }
}
void Fluid::record(const Params& params, int iterations, bool step, bool reset) {
    auto cmd = gpu.cmd;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    gpu.stamp(0);
    // Paused frames still draw ImGui, but unchanged field views can reuse the output.
    Params key = params;
    key.dt = 0;
    key.mouse = key.delta = {};
    reused = initialized && !reset && !step && std::memcmp(&lastDraw, &key, sizeof key) == 0;
    if (reused) {
        for (int i = 1; i <= Stages; ++i)
            gpu.stamp(i);
        return;
    }
    lastDraw = key;
    if (reset || !initialized) {
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkClearColorValue zero{};
        for (auto& field : fields) {
            if (!field.handle)
                continue;
            VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            b.image = field.handle;
            b.subresourceRange = range;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, transfer, 0, 0, nullptr, 0, nullptr,
                                 1, &b);
            vkCmdClearColorImage(cmd, field.handle, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
        }
        current = 0;
        initialized = true;
        barrier(cmd, transfer, compute);
    } else
        barrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, compute);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof params, &params);
    if (coupled) {
        recordPhases(iterations, step, reset, params.mode == 0);
        return;
    }
    if (water) {
        recordWater(iterations, step, reset);
        return;
    }
    // Even Jacobi counts always leave the final solution in Pressure.
    for (int i = 0; i < Stages; i++) {
        if (i == Display && volume && params.mode == 0)
            classify();
        if (passes[i] && (step || i >= Lighting)) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, passes[i]);
            int count = i == Solve ? 2 * (iterations / 2) : 1;
            for (int k = 0; k < count; k++) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1,
                                        &sets[current][k % 2], 0, nullptr);
                if (volume && i < Display)
                    vkCmdDispatch(cmd, VolumeN / 8, VolumeN / 8, VolumeN / 4);
                else if (i == Bloom)
                    vkCmdDispatch(cmd, N / 64, N / 64, 1);
                else
                    vkCmdDispatch(cmd, N / 16, N / 16, 1);
                barrier(cmd, compute,
                        i == (fire ? Composite : Display) ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : compute);
            }
            if (i == Correct || i == React)
                current = 1 - current;
        }
        gpu.stamp(i + 1);
    }
}
void Fluid::classify() {
    auto cmd = gpu.cmd;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, occupancy);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[current][0], 0, nullptr);
    if (coupled)
        vkCmdDispatch(cmd, GridX / 8, GridY / 8, GridZ / 8);
    else
        vkCmdDispatch(cmd, VolumeN / 8, VolumeN / 8, VolumeN / 8);
    barrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
}
void Fluid::groupParticles(bool screen) {
    auto cmd = gpu.cmd;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, screen ? groupScreen : groupGrid);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[0][0], 0, nullptr);
    vkCmdDispatch(cmd, N / 16, N / 16, 1);
    barrier(cmd, compute, compute);
}
void Fluid::recordWater(int iterations, bool step, bool reset) {
    auto cmd = gpu.cmd;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    for (int i = 0; i < LiquidPassCount; i++) {
        if (i == Seed ? reset : i >= ClearScreen || step) {
            if (i == Scatter || i == Splat)
                groupParticles(i == Splat);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, passes[i]);
            int count = i == Poisson ? 2 * (iterations / 2) : 1;
            for (int k = 0; k < count; k++) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[0][k % 2], 0,
                                        nullptr);
                if (i == Scatter)
                    vkCmdDispatch(cmd, GridX / 4, GridY / 4, GridZ / 4);
                else if (i >= ClearGrid && i <= Gradient)
                    vkCmdDispatch(cmd, GridX / 8, GridY / 8, GridZ / 4);
                else
                    vkCmdDispatch(cmd, N / 16, N / 16, 1);
                barrier(cmd, compute, i == Shade ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : compute);
            }
        }
        gpu.stamp(i + 1);
    }
}
void Fluid::recordPhases(int iterations, bool step, bool reset, bool composite) {
    auto cmd = gpu.cmd;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    auto dispatch = [&](VkPipeline pipeline, bool grid = true, int count = 1) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        for (int k = 0; k < count; ++k) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &sets[0][k % 2], 0,
                                    nullptr);
            if (pipeline == passes[Scatter])
                vkCmdDispatch(cmd, GridX / 4, GridY / 4, GridZ / 4);
            else if (grid)
                vkCmdDispatch(cmd, GridX / 8, GridY / 8, GridZ / 4);
            else
                vkCmdDispatch(cmd, N / 16, N / 16, 1);
            barrier(cmd, compute,
                    pipeline == gasPasses[CompositePhases] ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : compute);
        }
    };
    if (reset)
        dispatch(passes[Seed], false);
    if (step) {
        dispatch(passes[ClearGrid]);
        gpu.stamp(1);
        groupParticles(false);
        dispatch(passes[Scatter]);
        gpu.stamp(2);
        dispatch(passes[Normalize]);
        gpu.stamp(3);
        dispatch(gasPasses[Interact]);
        gpu.stamp(4);
        dispatch(passes[Flux]);
        dispatch(passes[Poisson], true, iterations & ~1);
        dispatch(passes[Gradient]);
        gpu.stamp(5);
        dispatch(passes[Gather], false);
        gpu.stamp(6);
        dispatch(gasPasses[GasDiv]);
        gpu.stamp(7);
        dispatch(gasPasses[GasSolve], true, 32);
        gpu.stamp(8);
        dispatch(gasPasses[GasProject]);
    } else {
        for (int i = 1; i <= 8; i++)
            gpu.stamp(i);
    }
    gpu.stamp(9);
    dispatch(passes[ClearScreen], false);
    groupParticles(true);
    dispatch(passes[Splat], false);
    gpu.stamp(10);
    dispatch(passes[BlurX], false);
    dispatch(passes[BlurY], false);
    gpu.stamp(11);
    dispatch(passes[Shade], false);
    gpu.stamp(12);
    if (composite)
        classify();
    dispatch(gasPasses[CompositePhases], false);
    gpu.stamp(13);
}
Fluid::~Fluid() {
    auto device = gpu.device;
    vkDeviceWaitIdle(device);
    if (texture)
        ImGui_ImplVulkan_RemoveTexture(texture);
    vkDestroyPipeline(device, occupancy, nullptr);
    vkDestroyPipeline(device, groupGrid, nullptr);
    vkDestroyPipeline(device, groupScreen, nullptr);
    for (auto pipeline : gasPasses)
        vkDestroyPipeline(device, pipeline, nullptr);
    for (auto pipeline : passes)
        vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, bindings, nullptr);
    vkDestroySampler(device, sampler, nullptr);
    for (auto& img : fields) {
        vkDestroyImageView(device, img.view, nullptr);
        vkDestroyImage(device, img.handle, nullptr);
        vkFreeMemory(device, img.memory, nullptr);
    }
}
