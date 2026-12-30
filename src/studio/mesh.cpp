#include "studio.hpp"
#include <fstream>
namespace studio {
// Generate the contour loops directly from the twelve cube edges. Ambiguous
// checkerboard faces connect around negative corners on both adjacent cubes.
std::array<uint, 256 * 12> buildMcTable() {
    constexpr int faces[6][4] = {{0, 5, 1, 4},   {2, 7, 3, 6},  {0, 9, 2, 8},
                                 {1, 11, 3, 10}, {4, 10, 6, 8}, {5, 11, 7, 9}};
    constexpr int corners[6] = {0, 4, 0, 2, 0, 1};
    constexpr int ends[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                 {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    std::array<uint, 256 * 12> table{};
    for (int mask = 1; mask < 255; mask++) {
        int adjacent[12][2]{}, degree[12]{};
        auto link = [&](int a, int b) {
            if (degree[a] >= 2 || degree[b] >= 2)
                throw std::logic_error("MC face degree");
            adjacent[a][degree[a]++] = b;
            adjacent[b][degree[b]++] = a;
        };
        for (int j = 0; j < 6; j++) {
            int edges[4]{}, count = 0;
            for (int e : faces[j]) {
                if (((mask >> ends[e][0]) ^ (mask >> ends[e][1])) & 1)
                    edges[count++] = e;
            }
            if (count == 2)
                link(edges[0], edges[1]);
            if (count == 4) {
                int first = (mask >> corners[j]) & 1;
                link(edges[first], edges[first + 1]);
                link(edges[first + 2], edges[(first + 3) % 4]);
            }
        }
        auto* t = table.data() + mask * 12;
        bool seen[12]{};
        for (int start = 0; start < 12; start++) {
            if (!degree[start] || seen[start])
                continue;
            int prev = -1, e = start, loop[12]{}, n = 0;
            while (!seen[e]) {
                if (degree[e] != 2)
                    throw std::logic_error("Open MC contour");
                seen[e] = true;
                loop[n++] = e;
                int next = adjacent[e][int(adjacent[e][0] == prev)];
                prev = e;
                e = next;
            }
            if (e != start || n < 3)
                throw std::logic_error("Broken MC contour");
            for (int j = 1; j < n - 1; j++)
                t[++t[0]] = uint(start | (loop[j] << 4) | (loop[j + 1] << 8));
        }
        if (t[0] == 0 || t[0] > 10)
            throw std::logic_error("MC table capacity");
    }
    return table;
}
void Device::makeRaster() {
    VkImageCreateInfo depth{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    depth.imageType = VK_IMAGE_TYPE_2D;
    depth.extent = images[waterHit].size;
    depth.format = VK_FORMAT_D32_SFLOAT;
    depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.mipLevels = depth.arrayLayers = 1;
    check(vkCreateImage(dev, &depth, nullptr, &meshDepth.handle));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, meshDepth.handle, &req);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.memoryTypeIndex = gpu.memoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    alloc.allocationSize = req.size;
    allocated += req.size;
    check(vkAllocateMemory(dev, &alloc, nullptr, &meshDepth.memory));
    check(vkBindImageMemory(dev, meshDepth.handle, meshDepth.memory, 0));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = meshDepth.handle;
    view.format = depth.format;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(dev, &view, nullptr, &meshDepth.view));
    // Only the attachment size changes between scenes. Viewport and scissor
    // are dynamic, and the color and depth formats are fixed.
    if (meshPipeline)
        return;
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (int i = 0; i < 2; i++) {
        std::ifstream stream(shaders / (i ? "mesh.frag.spv" : "mesh.vert.spv"),
                             std::ios::binary | std::ios::ate);
        auto bytes = stream.tellg();
        if (bytes <= 0 || size_t(bytes) % 4)
            throw std::runtime_error("Missing mesh shader");
        std::vector<uint> code(size_t(bytes) / 4);
        stream.seekg(0);
        stream.read(reinterpret_cast<char*>(code.data()), bytes);
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.pCode = code.data();
        mi.codeSize = size_t(bytes);
        stages[i] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].pName = "main";
        check(vkCreateShaderModule(dev, &mi, nullptr, &stages[i].module));
    }
    VkPipelineRenderingCreateInfo render{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    render.colorAttachmentCount = 1;
    render.pColorAttachmentFormats = &images[waterHit].format;
    render.depthAttachmentFormat = depth.format;
    VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rast.lineWidth = 1;
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = 15;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo stateInfo{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    stateInfo.dynamicStateCount = 2;
    stateInfo.pDynamicStates = dynamic;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &render};
    info.layout = layout;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &ia;
    info.pRasterizationState = &rast;
    info.pDepthStencilState = &ds;
    info.pMultisampleState = &ms;
    info.pViewportState = &viewport;
    info.pColorBlendState = &blend;
    info.pDynamicState = &stateInfo;
    auto result = vkCreateGraphicsPipelines(dev, cache, 1, &info, nullptr, &meshPipeline);
    for (auto s : stages)
        vkDestroyShaderModule(dev, s.module, nullptr);
    check(result);
}
void Device::raster(ivec2 size) {
    sync();
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.image = meshDepth.handle;
    b.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    b.dstAccessMask =
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &b);
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = images[waterHit].image.view;
    color.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = meshDepth.view;
    depth.imageLayout = b.newLayout;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil.depth = 1;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea.extent = {uint(size.x), uint(size.y)};
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &color;
    ri.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &ri);
    VkViewport vp{0, 0, float(size.x), float(size.y), 0, 1};
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, meshPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
    vkCmdDrawIndirect(cmd, buffers[state].handle, offsetOf(kVertexCount), 1, sizeof(VkDrawIndirectCommand));
    vkCmdEndRendering(cmd);
    sync();
}
} // namespace studio
