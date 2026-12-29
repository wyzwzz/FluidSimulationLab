#pragma once
#include "lab.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <array>
#include <map>
#include <string_view>
#include <utility>
#include <stdexcept>
#include <iostream>
#include <cstdint>

namespace studio {
using namespace glm;
using uint = uint32_t;
enum Scenario {
#define SCENE(i, id, ...) id = i,
#include "catalog.inc"
#undef SCENE
    Count
};
struct Preset {
    const char* key;
    const char* title;
    int stage, water, gas;
    float height, yaw, pitch, distance;
};
inline constexpr Preset catalog[] = {
#define SCENE(i, id, ...) {__VA_ARGS__},
#include "catalog.inc"
#undef SCENE
};
static_assert(std::size(catalog) == Count);
struct Options {
    std::string scene{"dam"}, medium{}, quality{"live"}, path{"mesh"}, suite{"all"}, kernel{"auto"};
    fs::path folder, model, environment;
    bool recording{}, forceSoftware{}, sync{}, fixed{}, noUi{}, dynamic{}, dynamicParticles{}, fullSteps{},
        flip{}, stationary{};
    int width{}, height{}, frames{}, resolution{}, particles{}, rate{60}, cycles{1};
};
struct Frame {
#define V4(name) vec4 name{};
#define I4(name) ivec4 name{};
#include "params.inc"
#undef V4
#undef I4
};
struct Push {
    ivec4 work{};
    vec4 step{};
};
struct Triangle {
    vec4 a, b, c, na, nb, nc, uv;
};
struct Node {
    vec4 lo, hi;
};
struct Material {
    vec4 base, params, atlas;
};
struct World {
    std::vector<Triangle> triangles;
    std::vector<Node> nodes;
    std::vector<Material> materials;
    std::vector<vec4> sky;
    std::vector<uint8_t> atlas, blue;
    int skyW{}, skyH{}, atlasW{}, atlasH{};
    int colliders{};
    uint material(vec3 color, float rough = .45f, float metal = 0, float emission = 0, int pattern = 0);
    void face(vec3 a, vec3 b, vec3 c, uint mat, bool solid = false);
    void box(vec3 center, vec3 half, uint mat, bool solid = false, mat3 basis = mat3(1));
    void cylinder(vec3 a, vec3 b, float r, uint mat, bool solid = false, int sides = 32);
    void load(const Options& opts, int stage, int scenario);
    void loadGltf(const fs::path& path);
    void garden(uint stone, uint wood);
    void finish();
};
// Byte offsets for GPU-generated dispatch/draw commands and feedback.
#define WORD(name, index) inline constexpr uint name = index;
#include "counters.inc"
#undef WORD
static_assert(kGatherZ - kGatherX == 2 && kFirstInstance - kVertexCount == 3);
static_assert(kBricksZ - kBricksX == 2 && kSurfaceZ - kSurfaceX == 2 && kTileFallback < 64);
inline constexpr uint offsetOf(uint word) { return word * sizeof(uint); }
enum Slot {
    uniforms = 0,
#define IMG2(i, n, f, ...) n = i,
#define IMG3 IMG2
#define BUF IMG2
#define SAMP2 IMG2
#define SAMP3 IMG2
#include "slots.inc"
#undef IMG2
#undef IMG3
#undef BUF
#undef SAMP2
#undef SAMP3
    NumSlots
};
struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
    void* mapped{};
    VkDeviceSize bytes{};
};
struct Texture {
    Image image{};
    VkExtent3D size{};
    VkFormat format{};
};
struct Acceleration {
    Buffer storage;
    VkAccelerationStructureKHR handle{};
};
struct CapacityError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Layout {
    int W = 1920, H = 1080;
    int gridScale = 1, particleCount = 1048576, gasSize = 192;
    bool water = false, gas = false;
};
enum Group {
    Setup,
    Deposit,
    Forces,
    PressureMG,
    Particles,
    Secondary,
    GasStep,
    Lighting,
    Scene,
    Reconstruct,
    Transport,
    Optical,
    Post,
    Groups
};
static_assert(Groups == int(Stages));
inline constexpr const char* timings[] = {"setup",     "deposit", "forces", "pressure", "particles",
                                          "secondary", "gas",     "light",  "opaque",   "surface",
                                          "transport", "optics",  "post"};
class Device {
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool descriptorPool{};
    VkDescriptorSet set{}, alternate{};
    VkSampler clamp{}, repeat{};
    std::map<std::string, VkPipeline, std::less<>> kernels;
    VkCommandPool immediatePool{};
    VkCommandBuffer immediate{};
    VkPipelineCache cache{};
    void beginUpload();
    void flush();
    void buildAS(const World& world);
    void upload(Slot slot, const void* data, size_t bytes);
    Acceleration blas, tlas;
    Image meshDepth{};
    VkPipeline meshPipeline{};
    void makeRaster();

  public:
    Gpu& gpu;
    VkDevice dev;
    VkCommandBuffer cmd{};
    VkQueue workQueue{};
    VkPipelineLayout layout{};
    fs::path shaders;
    bool rt{};
    uint64_t allocated{};
    Layout config;
    std::array<Texture, NumSlots> images{};
    std::array<Buffer, NumSlots> buffers{};
    VkDescriptorSet output[2]{};
    explicit Device(Gpu& g, fs::path root, bool software);
    Device(const Device&) = delete;
    ~Device();
    void prepare(const Layout& cfg, const World& world);
    void release();
    Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host = false);
    void destroy(Buffer& b);
    uint64_t address(Buffer buffer) const;
    void bind(const Frame& u);
    void swapParticles();
    void sync();
    void clear(Slot s, uint32_t value = 0);
    void fill(Slot s, uint32_t value = 0, VkDeviceSize offset = 0, VkDeviceSize bytes = VK_WHOLE_SIZE);
    void run(std::string_view kernel, ivec3 dispatch, Push push = {}, bool useRT = false);
    void indirect(std::string_view kernel, Slot slot, uint offset, Push push = {});
    VkPipeline pipeline(std::string_view name);
    std::vector<uint8_t> read(Slot slot, size_t bytes, VkDeviceSize offset = 0);
    void wait();
    void raster(ivec2 size);
};
inline int atlasSide(int n) { return n == 128 ? 15 : n == 192 ? 22 : n == 256 ? 27 : 35; }
inline int blocks(int size, int n) { return (size + n - 1) / n; }
std::array<uint, 256 * 12> buildMcTable();
int run(Gpu& g, const fs::path& root, const Options& options);
} // namespace studio
