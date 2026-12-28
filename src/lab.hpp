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
constexpr int Stages = 9;
using Times = std::array<double, Stages>;
inline constexpr const char* stageNames[] = {"advect",  "curl",      "force",   "divergence", "pressure",
                                             "project", "transport", "correct", "display"};

void check(VkResult r);

struct Image {
    VkImage handle{};
    VkImageView view{};
    VkDeviceMemory memory{};
};

struct Gpu {
    GLFWwindow* window{};
    VkInstance instance{};
    VkDebugUtilsMessengerEXT messenger{};
    VkPhysicalDevice physical{};
    VkPhysicalDeviceProperties props{};
    uint32_t family{};
    VkDevice device{};
    VkQueue queue{};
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

    void init(bool validation, bool automated, bool vsync);
    void recreate();
    void releaseSwap();
    uint32_t memoryType(uint32_t mask, VkMemoryPropertyFlags flags) const;
    VkImageView makeView(VkImage image, VkFormat fmt);
    bool begin();
    void finish(const fs::path& screenshot = {});
    void stamp(int slot);
    void wait();
    std::vector<unsigned char> read(VkImage image, VkImageLayout layout, uint32_t w, uint32_t h,
                                    uint32_t bytes);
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
};
static_assert(sizeof(Params) == 96);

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
    FieldCount
};
struct Fluid {
    Gpu& gpu;
    Image fields[FieldCount]{};
    VkSampler sampler{};
    VkDescriptorSetLayout bindings{};
    VkDescriptorPool pool{};
    VkDescriptorSet sets[2][2]{};
    VkDescriptorSet texture{};
    VkPipelineLayout layout{};
    VkPipeline passes[Stages]{};
    int current{};
    bool initialized{};
    explicit Fluid(Gpu& g) : gpu(g) {}
    void init(const fs::path& path);
    void record(const Params& params, int iterations, bool step, bool reset);
    ~Fluid();
};

struct Controls {
    Params p;
    bool paused{}, single{}, reset{true}, dragging{}, stirring{}, automaticColor{true};
    int iterations{48};
    Vec last{}, offset{};
    ImVec2 origin{};
    float side{};
    Times smooth{};
    double renderMs{};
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
};
