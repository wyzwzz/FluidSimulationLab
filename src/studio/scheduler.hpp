#pragma once
#include "studio.hpp"
namespace studio {
struct Work {
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkQueryPool timestamps{};
    Buffer download{};
    Times ms{};
    double wall{}, draw{};
    float step{};
    int projections{}, resolution{};
    int serial{}, scene{}, steps{}, gasSteps{};
    ivec2 size{};
    uint64_t bytes{};
    bool instrumented{};
};

// Simulation state is carried forward on a single queue. Only the two final
// images, small readback buffers and recording resources are double buffered.
// The presentation queue can composite N-1 while the simulator advances N.
class Scheduler {
    Device& device;
    Gpu& gpu;
    void destroy();
    int latest{};

  public:
    std::array<Work, 2> frames{};
    std::array<uint, 64> counters{};
    VkSemaphore timeline{};
    explicit Scheduler(Device& d, bool sync);
    Scheduler(const Scheduler&) = delete;
    ~Scheduler();
    void begin(Work& w);
    void stamp(Work& w, int index);
    void submit(Work& w);
    void finish(Work& w);
    void feedback(const Work& w);
};
} // namespace studio
