#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <cstring>
namespace studio {
Scheduler::Scheduler(Device& d, bool sync) : device(d), gpu(d.gpu) {
    device.workQueue = gpu.queue;
    try {
        if (gpu.background && gpu.timeline && !sync) {
            VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
            type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
            VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
            check(vkCreateSemaphore(d.dev, &info, nullptr, &timeline));
            device.workQueue = gpu.background;
        }
        for (auto& slot : frames) {
            slot.download = d.buffer(sizeof(counters), VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
            if (!timeline)
                continue;
            VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pool.queueFamilyIndex = gpu.family;
            check(vkCreateCommandPool(d.dev, &pool, nullptr, &slot.pool));
            VkCommandBufferAllocateInfo cmd{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            cmd.commandPool = slot.pool;
            cmd.commandBufferCount = 1;
            check(vkAllocateCommandBuffers(d.dev, &cmd, &slot.cmd));
            VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            query.queryType = VK_QUERY_TYPE_TIMESTAMP;
            query.queryCount = Groups + 1;
            check(vkCreateQueryPool(d.dev, &query, nullptr, &slot.timestamps));
        }
    } catch (...) {
        destroy();
        throw;
    }
    std::cout << "Studio schedule " << (timeline ? "async | two frames" : "synchronous") << std::endl;
}
void Scheduler::destroy() {
    vkDeviceWaitIdle(device.dev);
    for (auto& w : frames) {
        device.destroy(w.download);
        vkDestroyQueryPool(device.dev, w.timestamps, nullptr);
        vkDestroyCommandPool(device.dev, w.pool, nullptr);
    }
    vkDestroySemaphore(device.dev, timeline, nullptr);
}
Scheduler::~Scheduler() { destroy(); }
void Scheduler::begin(Work& w) {
    if (timeline) {
        check(vkResetCommandPool(device.dev, w.pool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(w.cmd, &begin));
        vkCmdResetQueryPool(w.cmd, w.timestamps, 0, Groups + 1);
        device.cmd = w.cmd;
    } else
        device.cmd = gpu.cmd;
    stamp(w, 0);
}
void Scheduler::stamp(Work& w, int index) {
    if (timeline)
        vkCmdWriteTimestamp(w.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, w.timestamps, index);
    else
        gpu.stamp(index);
}
void Scheduler::submit(Work& w) {
    device.sync();
    const VkBufferCopy copy{0, 0, sizeof(counters)};
    vkCmdCopyBuffer(device.cmd, device.buffers[state].handle, w.download.handle, 1, &copy);
    makeReadbackVisible(device.cmd);
    if (!timeline)
        return;
    check(vkEndCommandBuffer(w.cmd));
    uint64_t value = w.serial;
    VkTimelineSemaphoreSubmitInfo time{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    time.signalSemaphoreValueCount = 1;
    time.pSignalSemaphoreValues = &value;
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO, &time};
    info.commandBufferCount = 1;
    info.pCommandBuffers = &w.cmd;
    info.signalSemaphoreCount = 1;
    info.pSignalSemaphores = &timeline;
    check(vkQueueSubmit(device.workQueue, 1, &info, VK_NULL_HANDLE));
}
void Scheduler::feedback(const Work& w) {
    if (w.serial <= latest)
        return;
    latest = w.serial;
    std::memcpy(counters.data(), w.download.mapped, sizeof(counters));
}
void Scheduler::finish(Work& w) {
    if (timeline) {
        uint64_t value = w.serial;
        VkSemaphoreWaitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
        wait.semaphoreCount = 1;
        wait.pSemaphores = &timeline;
        wait.pValues = &value;
        check(vkWaitSemaphores(device.dev, &wait, UINT64_MAX));
        uint64_t ticks[Groups + 1];
        check(vkGetQueryPoolResults(device.dev, w.timestamps, 0, Groups + 1, sizeof ticks, ticks,
                                    sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT));
        for (int j = 0; j < Groups; j++)
            w.ms[j] = (ticks[j + 1] - ticks[j]) * 1e-6 * gpu.props.limits.timestampPeriod;
    }
    feedback(w);
}

void App::memoryBudget() {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT b{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    if (gpu.budget)
        props.pNext = &b;
    vkGetPhysicalDeviceMemoryProperties2(gpu.physical, &props);
    budgetBytes = usageBytes = 0;
    for (uint j = 0; j < props.memoryProperties.memoryHeapCount; j++) {
        auto heap = props.memoryProperties.memoryHeaps[j];
        if (!(heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT))
            continue;
        budgetBytes += gpu.budget ? b.heapBudget[j] : heap.size;
        if (gpu.budget)
            usageBytes += b.heapUsage[j];
    }
    maxUsage = std::max(maxUsage, usageBytes);
}
void App::completed(double now) {
    if (frame) {
        Work& previous = queue.frames[(frame - 1) & 1];
        previous.wall = 1000 * (now - last);
        previous.draw = gpu.drawMs;
        if (!queue.timeline) {
            previous.ms = gpu.ms;
            queue.feedback(previous);
        }
    }
    last = now;
}
void App::benchmark(Work& slot) {
    queue.finish(slot);
    auto data = static_cast<const uint*>(slot.download.mapped);
    const uint secondary = data[kSpray] + data[kFoam] + data[kBubble] + data[kMist];
    peakPages = std::max(peakPages, data[kBricksX]);
    peakParticles = std::max(peakParticles, data[kLive]);
    peakSecondary = std::max(peakSecondary, secondary);
    overflow = std::max(overflow, data[kMeshOverflow] + data[kDropped]);
    invalid = std::max(invalid, data[kInvalid]);
    if (slot.serial % 60 == 0)
        memoryBudget();
    double elapsed = std::accumulate(slot.ms.begin(), slot.ms.end(), 0.);
    // Presentation can overlap work. Account for both queues separately.
    double total = queue.timeline ? std::max(elapsed, slot.draw) : elapsed + slot.draw;
    for (int j = 0; j < Groups; j++)
        times[j] += .09f * (float(slot.ms[j]) - times[j]);
    avgTotal += .09f * (float(total) - avgTotal);
    if (automated && !opts.recording) {
        csv << slot.serial - 1 << "," << catalog[slot.scene].key << "," << slot.wall << "," << total << ","
            << slot.size.x << "," << slot.size.y << "," << slot.bytes;
        for (double t : slot.ms)
            csv << "," << t;
        csv << "," << slot.draw << "," << int(!slot.instrumented) << "," << usageBytes << "," << budgetBytes
            << "," << data[kLive] << "," << secondary << "," << data[kBricksX] << "," << slot.steps << ","
            << slot.gasSteps << "," << data[kInvalid] << "," << data[kMeshOverflow] + data[kDropped] << ","
            << slot.step << "," << slot.projections << "," << data[kTileFallback] << "," << slot.resolution
            << "\n";
        if (!slot.instrumented) {
            wallTimes.push_back(slot.wall);
            gpuTimes.push_back(total);
        }
    }
    // A step can become much more expensive within a few frames (wave
    // impact, a second projection). Respond before the timing warmup ends.
    // Recovery is deliberately slower to avoid alternating between budgets.
    const bool particles = ctl.adaptive && cfg.water && opts.suite != "adapt";
    if ((!ctl.dynamic && !particles) || slot.step <= 0 || ctl.paused || slot.scene != ctl.scenario)
        return;
    float target = (cfg.gridScale == 2 ? 1000.f / 30 : 1000.f / 60) * .92f;
    float recent = std::clamp(float(total), avgTotal * .90f, avgTotal * 1.45f);
    float cost = .25f * avgTotal + .75f * recent;
    bool reduce = cost > target * 1.035f;
    if (frame - lastAdjustment < (reduce ? 8 : 36))
        return;
    // As the impact subsides, restore pixels first. Splitting particles
    // consumes solver time and needs more sustained headroom.
    bool restorePixels = ctl.dynamic && ctl.scale < 1 && avgTotal < target * .915f && cost < target * .97f;
    bool restoreParticles =
        particles && ctl.particleRatio < 1 && avgTotal < target * .82f && cost < target * .86f;
    if (!reduce && (slot.instrumented || (!restorePixels && !restoreParticles)))
        return;
    // Particle transfers scale roughly with the number of active samples.
    // Pixel cost scales with area. Prefer keeping image detail when the
    // solver can shed work from the liquid interior.
    float ratio = target / std::max(cost, .1f);
    if (particles && (reduce || restoreParticles))
        ctl.particleRatio = std::clamp(ctl.particleRatio * std::clamp(ratio, .8f, 1.04f), .52f, 1.f);
    if (ctl.dynamic && (reduce || restorePixels)) {
        float minFactor = particles && ctl.particleRatio > .53f ? .935f : .89f;
        ctl.scale = std::clamp(ctl.scale * std::clamp(std::sqrt(ratio), minFactor, 1.06f), .55f, 1.f);
    }
    lastAdjustment = frame;
}
void App::performancePanel() {
    if (ImGui::CollapsingHeader("实时预算")) {
        const char* presets[] = {"实时 1080p", "高质量 1440p"};
        int mode = ctl.cinema ? 1 : 0;
        if (ImGui::Combo("画质", &mode, presets, 2))
            quality(mode != 0);
        if (cfg.water) {
            const char* names[] = {"104 万", "210 万", "419 万", "839 万"};
            if (ImGui::Combo("粒子上限", &ctl.particleLevel, names, 4)) {
                ctl.linear = ctl.particleLevel > 0;
                ctl.rebuild = true;
            }
        }
        ImGui::Text("%s  %d FPS", queue.timeline ? "异步双队列" : "同步队列", cfg.gridScale == 2 ? 30 : 60);
        ImGui::Checkbox("动态分辨率", &ctl.dynamic);
        slider("渲染比例", &ctl.scale, .55f, 1.f, "%.2f");
        if (cfg.water) {
            ImGui::Checkbox("自适应粒子", &ctl.adaptive);
            if (ctl.adaptive)
                slider("目标粒子比例", &ctl.particleRatio, .52f, 1.f);
        }
        ImGui::Text("资源分配  %.0f MiB", device.allocated / 1048576.);
        if (gpu.budget)
            ImGui::Text("显存用量  %.0f / %.0f MiB", usageBytes / 1048576., budgetBytes / 1048576.);
        if (overflow || invalid)
            ImGui::TextColored(ImVec4(1, .47f, .2f, 1), "数值异常 %u   溢出 %u", invalid, overflow);
    }
}
} // namespace studio
