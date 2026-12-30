#pragma once
#include "scheduler.hpp"
#include <fstream>
namespace studio {
// Keep text entry (Ctrl-click) within the same bounds as dragging.
inline bool slider(const char* label, float* value, float lo, float hi, const char* format = "%.3f",
                   ImGuiSliderFlags flags = 0) {
    return ImGui::SliderFloat(label, value, lo, hi, format, flags | ImGuiSliderFlags_AlwaysClamp);
}
inline bool slider(const char* label, int* value, int lo, int hi) {
    return ImGui::SliderInt(label, value, lo, hi, "%d", ImGuiSliderFlags_AlwaysClamp);
}
struct Camera {
    vec3 target{48, 24, 32};
    float yaw = .4f, pitch = .28f, distance = 148.f, fov = 38, aperture = 0, focus = 135;
    bool free{}, orbit{};
};
struct Control {
    bool whitewater = true;
    float foam = 1, emission = 1, motor = 3, rotation = 1.8f, flowRate = 1, bodyDensity = .61f;
    int method = 1, cycles = 1;
    float viscosity = .04f, tension = .16f, cfl = 1.6f, blend = .96f;
    bool resample = true, emit = true, drain = true;
    int scenario = Dam, stage = 1, medium{}, surface = 1, debug{};
    float sun = -.87f, azimuth = .67f, ev = 0, bloom = .16f, history = .83f, ambient = 1.f;
    float speed = 1, scale = 1;
    bool shadows = true, taa = true, ae = true, glow = true, show = true, paused{}, single{}, reset = true;
    bool coupling = true, pilot = true, heater = true;
    float heatTransfer = 22, condense = 2.2f, power = 3.15f, latent = 4.2f, dragRate = 14, dryTime = 1.14f;
    float hoseDelay = 1.65f, pilotPower = 1.28f;
    bool fuel = true, oxygen = true, open = true, embers = true, multiscatter = true, noise = true;
    float lift = 1.15f, vort = 14, turbulent = 4.5f, wind = 0, thermalDiff = .9f, settling = 2.5f, feed = 1,
          burnRate = 3.7f, oxygenFeed = 1, smokeYield = .13f, emissionGain = 1, extinction = 1,
          anisotropy = .38f;
    int resolution = 192, gasSteps = 1;
    int particleLevel{};
    bool cinema{}, reduced{};
    float gasCfl = 3.85f;
    int volumeScale = 2;
    bool multiRate{}, linear{}, dynamic{}, adaptive{}, rebuild = true, classic{};
    float particleRatio = 1;
};
struct App {
    Gpu& gpu;
    Device device;
    Scheduler queue;
    int outputIndex{};
    ivec2 outputSize{};
    const Options opts;
    World world;
    Control ctl;
    Frame params;
    Layout cfg;
    Camera camera;
    int frame{}, tick{}, simFrame{}, failures{}, skipUntil{};
    int requestedScene = -1;
    int lastAdjustment{}, lastGridChange{};
    double lastTracer{};
    uint64_t maxUsage{}, budgetBytes{}, usageBytes{};
    uint overflow{}, invalid{}, peakPages{}, peakParticles{}, peakSecondary{};
    bool automated{}, first = true, step{}, capture{};
    float time{}, dt{}, avgTotal{};
    ivec2 pixels{};
    vec4 pointer{}, drag{};
    std::array<float, Groups> times{};
    std::ofstream csv;
    double last{};
    std::vector<double> wallTimes, gpuTimes;
    void benchmark(Work& slot);
    void completed(double now);
    void memoryBudget();
    void performancePanel();
    App(Gpu& g, const fs::path& path, const Options& opt);
    void select(int id);
    void reload();
    void quality(bool high);
    void input();
    void draw();
    void constants();
    void setFluid(int medium);
    void liquidConstants();
    void liquidStep();
    void initSolid();
    void liquidPanel();
    void surface();
    void gasConstants();
    void gasStep();
    void gasLight();
    void gasRender();
    void gasPanel();
    void phasePanel();
    void phaseConstants();
    void exchangeHeat();
    void inspectPhase();
    double initialMass{}, lastMass{}, lastHeat{}, lastSteam{}, lastGasHeat{}, lastGasFuel{}, initialInventory{};
    double peakBurn{}, peakCondensed{}, peakSteam{}, peakWet{}, peakChar{};
    double initialBurn{}, quenchedBurn{}, lastBurn{}, peakDrip{};
    void inspectGas();
    void whitewater();
    const uint* stats() const { return queue.counters.data(); }
    ivec3 gridDispatch(int level = 0) const;
    int substeps = 1, gridSteps = 1;
    float maxSpeed = 0;
    quat previousBody{1, 0, 0, 0};
    float rotationTravel{};
    void dispatch();
    void testSceneMenu(int row);
    void test();
    void inspect();
    void inspectLiquid();
    void mark(Group i);
    void verify(bool value, std::string_view message);
    int loop();
};
} // namespace studio
