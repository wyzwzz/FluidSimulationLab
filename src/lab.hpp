#pragma once
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
constexpr uint32_t N = 1024;
constexpr uint32_t VolumeN = 128;
enum Stage {
    Advect,
    Curl,
    Force,
    Diverge,
    Solve,
    Project,
    Transport,
    Correct,
    React,
    Lighting,
    Display,
    Bloom,
    Composite,
    Stages
};
using Times = std::array<double, Stages>;
inline constexpr const char* stageNames[] = {"advect",  "curl",      "force",    "divergence", "pressure",
                                             "project", "transport", "correct",  "react",      "lighting",
                                             "display", "bloom",     "composite"};
static_assert(std::size(stageNames) == Stages);

constexpr uint32_t GridX = 96, GridY = 80, GridZ = 64;
enum LiquidPass {
    Seed,
    ClearGrid,
    Scatter,
    Normalize,
    Flux,
    Poisson,
    Gradient,
    Gather,
    ClearScreen,
    Splat,
    BlurX,
    BlurY,
    Shade,
    LiquidPassCount
};
inline constexpr const char* liquidNames[] = {"seed",    "clearGrid", "scatter", "normalize",   "flux",
                                              "poisson", "gradient",  "gather",  "clearScreen", "splat",
                                              "blurX",   "blurY",     "shade"};
static_assert(std::size(liquidNames) == LiquidPassCount && std::size(liquidNames) == Stages);
void check(VkResult r);
void makeReadbackVisible(VkCommandBuffer cmd);

struct StorageBuffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
};
struct Image {
    VkImage handle{};
    VkImageView view{};
    VkDeviceMemory memory{};
};

struct Gpu {
    // Only one experiment is recorded at a time. Neither mode needs these
    // scratch buffers across frames, even when redrawing a paused scene.
    StorageBuffer bins, front, thickness;
    GLFWwindow* window{};
    VkInstance instance{};
    VkDebugUtilsMessengerEXT messenger{};
    VkPhysicalDevice physical{};
    VkPhysicalDeviceProperties props{};
    uint32_t family{};
    VkDevice device{};
    VkQueue queue{}, background{};
    bool rayQuery{}, budget{}, timeline{}, graphicsOnly{};
    VkSurfaceKHR surface{};
    VkSwapchainKHR swap{};
    VkExtent2D size{};
    VkFormat format{};
    VkPresentModeKHR presentMode{};
    std::vector<VkImage> buffers;
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> ready;
    VkSemaphore acquired{};
    VkFence fence{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkQueryPool queries{};
    uint32_t index{};
    int errors{}, warnings{};
    bool resize{}, gui{}, timing{};
    Times ms{};
    double drawMs{};

    void init(bool validation, bool automated, bool vsync, int width = 1240, int height = 900);
    void recreate();
    void releaseSwap();
    uint32_t memoryType(uint32_t mask, VkMemoryPropertyFlags flags) const;
    VkImageView makeView(VkImage image, VkFormat fmt, bool volume = false);
    bool begin();
    void finish(const fs::path& screenshot = {}, VkSemaphore completion = {}, uint64_t serial = 0);
    void stamp(int slot);
    void wait();
    std::vector<unsigned char> read(VkImage image, VkImageLayout layout, uint32_t w, uint32_t h, uint32_t bytes,
                                    uint32_t depth = 1, VkBuffer source = VK_NULL_HANDLE);
    ~Gpu();
};

struct Vec {
    float x{}, y{};
};
struct Params {
    Vec mouse{}, delta{}, center{.50f, .51f}, wall{};
    float dt{1.f / 120}, time{}, radius{.085f}, brush{.035f};
    float lift{.42f}, swirl{20}, decay{.46f}, wind{};
    float color[3]{.13f, .84f, 1.f};
    float jet{.44f};
    int stroke{}, mode{}, emit{1}, obstacle{1};
    float yaw{.42f}, pitch{.18f}, distance{1.68f}, extinction{68};
    float lightAngle{-2.43f}, shadow{1}, exposure{1.25f}, albedo{.92f};
};
static_assert(sizeof(Params) == 128);

enum Field {
    Velocity,
    Temporary,
    Vorticity,
    Divergence,
    Pressure,
    Scratch,
    Dye,
    Predictor,
    Corrected,
    Output,
    FieldCount,
    Hdr = FieldCount,
    Glow,
    Hearth,
    FireFieldCount
};
enum LiquidField {
    OldMAC,
    NewMAC,
    Accum,
    Fluxes,
    WaterPressure,
    WaterScratch,
    Positions,
    Speeds,
    Front,
    WaterOutput,
    Thickness,
    FilterTemp,
    Surface,
    LiquidFields
};
static_assert(int(WaterOutput) == int(Output) && int(WaterPressure) == int(Pressure) &&
              int(LiquidFields) == int(FireFieldCount));
enum PhaseField {
    Atmosphere = LiquidFields,
    Plume,
    Air,
    Drift,
    Exchange,
    Transfer,
    GasRhs,
    GasPressure,
    GasScratch,
    PhaseFields
};
enum GasPass { Interact, GasDiv, GasSolve, GasProject, CompositePhases, GasPassCount };
inline constexpr const char* gasPassNames[] = {"interact", "gasDiv", "gasSolve", "gasProject",
                                               "compositePhases"};
inline constexpr const char* phaseNames[] = {"clear",  "scatter", "normalize", "interact",   "liquidProjection",
                                             "gather", "gasDiv",  "gasSolve",  "gasProject", "splat",
                                             "filter", "water",   "volume"};
static_assert(std::size(phaseNames) == Stages && std::size(gasPassNames) == GasPassCount);
enum class Mode { Planar, Smoke, Fire, Water, Coupled };
struct Fluid {
    Gpu& gpu;
    Image fields[PhaseFields]{};
    VkSampler sampler{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet sets[2][2]{};
    VkDescriptorSet texture{};
    VkPipelineLayout layout{};
    VkPipeline passes[Stages]{};
    Params lastDraw{};
    bool reused{};
    VkPipeline groupGrid{}, groupScreen{}, occupancy{};
    void classify();
    void groupParticles(bool screen);
    VkPipeline gasPasses[GasPassCount]{};
    int current{};
    bool initialized{};
    const bool volume, fire, water, coupled;
    Fluid(Gpu& g, Mode m)
        : gpu(g), volume(m != Mode::Planar), fire(m == Mode::Fire),
          water(m == Mode::Water || m == Mode::Coupled), coupled(m == Mode::Coupled) {}
    void init(const fs::path& path);
    void record(const Params& params, int iterations, bool step, bool reset);
    void recordWater(int iterations, bool step, bool reset);
    void recordPhases(int iterations, bool step, bool reset, bool composite);
    ~Fluid();
};

struct Combustion {
    float rate{3.9f}, ignition{.30f}, heat{2.45f}, soot{.13f};
    float supply{1.f}, cooling{2.05f}, bloom{.18f};
    int preset{};
    bool pilot{true};
};
struct Liquid {
    float gravity{112}, flip{.96f}, foam{.80f}, absorption{1.f}, smoothing{4.5f}, refraction{1};
    int preset{};
};
struct Coupling {
    float drag{16}, evaporation{1}, power{1}, steam{1};
    bool enabled{true}, feed{true}, hold{true}, automatic{true};
};
struct Controls {
    Coupling phase;
    bool coupled{}, switchPhases{};
    void setPhases(int preset);
    void phasePanel();
    Liquid liquid;
    bool water{}, switchWater{};
    void setWater(int preset);
    void waterPanel();
    Params p;
    Combustion burn;
    bool volume{}, fire{}, switchMode{}, switchFire{}, orbit{};
    void setPreset(int preset);
    Params push() const;
    void firePanel();
    explicit Controls(bool is3D) : volume(is3D) {
        if (volume) {
            p.obstacle = 0;
            p.radius = .10f;
            p.lift = .86f;
            p.swirl = 9.5f;
            p.decay = .64f;
            p.jet = .36f;
            p.brush = .055f;
            iterations = 36;
        }
    }
    bool paused{}, single{}, reset{true}, dragging{}, stirring{}, automaticColor{true};
    int iterations{48};
    Vec last{}, offset{};
    ImVec2 origin{};
    float side{};
    Times smooth{};
    double renderMs{};
    void volumeInput(Vec uv, bool inside);
    void input(Vec uv, bool left, bool right, bool pressed, bool inside);
    void draw(const Gpu& gpu, VkDescriptorSet texture);
};
void initStyle();

struct Acceptance {
    fs::path folder;
    std::vector<double> frameMs;
    std::vector<Times> passes;
    std::vector<double> drawing;
    int failures{};
    double last{};
    float centerX{};
    bool dragged{}, stirred{}, recording{};
    unsigned visited{};
    void observe(const Controls& c);
    void script(int frame, Controls& c, Gpu& gpu);
    fs::path capture(int frame) const;
    void inspect(int frame, Fluid& fluid);
    void sample(int frame, const Gpu& gpu);
    bool report(const Gpu& gpu);
    void script3D(int frame, Controls& c);
    void inspect3D(int frame, Fluid& f);
    fs::path capture3D(int frame) const;
    std::vector<unsigned char> frozenDensity, frozenView;
    bool volume{}, injection{}, fire{};
    void scriptFire(int frame, Controls& c);
    void inspectFire(int frame, Fluid& f);
    fs::path captureFire(int frame) const;
    bool water{};
    void scriptWater(int frame, Controls& c);
    void inspectWater(int frame, Fluid& f);
    fs::path captureWater(int frame) const;
    bool coupled{};
    void scriptPhases(int frame, Controls& c);
    void inspectPhases(int frame, Fluid& f);
    fs::path capturePhases(int frame) const;
    double waterBefore{}, steamBefore{}, quenched{}, noDragEnergy{}, noDragAir{};
    double sustained{}, fuelBefore{}, heatBefore{};
    int switches{};
    int frameCount() const { return recording ? (volume ? 600 : 1200) : 1800; }
    bool fixedStep(int frame) const {
        return !volume || recording || frame < (coupled ? 1570 : water ? 1000 : fire ? 1100 : 700);
    }
};
