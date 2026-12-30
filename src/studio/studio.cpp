#include "app.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <cstring>
#include <glm/gtc/constants.hpp>

namespace studio {
App::App(Gpu& g, const fs::path& path, const Options& opt)
    : gpu(g), device(g, path, opt.forceSoftware), queue(device, opt.sync), opts(opt) {
    automated = !opts.folder.empty();
    if (opts.suite == "switch" && (!automated || opts.recording || opts.noUi))
        throw std::runtime_error("Use --suite switch with --accept DIR and the UI enabled");
    cfg.W = opts.width;
    cfg.H = opts.height;
    ctl.show = !opts.noUi;
    ctl.dynamic = opts.dynamic;
    ctl.adaptive = opts.dynamicParticles;
    if (opts.kernel != "auto" && opts.kernel != "linear" && opts.kernel != "quadratic")
        throw std::runtime_error("Use --kernel linear or quadratic");
    quality(opts.quality == "cinema");
    if (opts.particles > 0)
        ctl.particleLevel = opts.particles == 8388608   ? 3
                            : opts.particles == 4194304 ? 2
                            : opts.particles == 2097152 ? 1
                                                        : 0;
    ctl.linear = opts.kernel == "linear" ||
                 (opts.kernel == "auto" && (opts.quality == "cinema" || opts.particles > 1048576));
    int found = -1;
    for (int i = 0; i < Count; i++)
        if (opts.scene == catalog[i].key)
            found = i;
    if (found < 0)
        throw std::runtime_error("Unknown scene: " + opts.scene);
    select(found);
    ctl.resolution = opts.resolution ? opts.resolution : opts.quality == "cinema" ? 256 : 192;
    if (opts.suite == "regrid") {
        if (ctl.scenario != Smoke)
            throw std::runtime_error("The regrid check uses --scene smoke");
        ctl.resolution = 256;
    }
    if (ctl.resolution == 384) {
        ctl.volumeScale = 3;
        if (ctl.multiRate)
            ctl.gasCfl = 6.65f;
    }
    if (opts.path == "screen")
        ctl.surface = 0;
    else if (opts.path == "sdf")
        ctl.surface = 2;
    else if (opts.path != "mesh")
        throw std::runtime_error("Use --surface mesh, screen or sdf");
    const std::string media[] = {"water", "milk", "oil", "honey", "mud"};
    if (!opts.medium.empty()) {
        auto it = std::find(std::begin(media), std::end(media), opts.medium);
        if (it == std::end(media))
            throw std::runtime_error("Use --medium water, milk, oil, honey or mud");
        setFluid(int(it - media));
    }
    ctl.method = opts.flip ? 0 : 1;
    if (opts.cycles < 1 || opts.cycles > 3)
        throw std::runtime_error("Use one to three V-cycles");
    ctl.cycles = opts.cycles;
    if (opts.rate != 30 && opts.rate != 60 && opts.rate != 120)
        throw std::runtime_error("Use --step-rate 30, 60 or 120");
    if (opts.frames < 0)
        throw std::runtime_error("Frame count cannot be negative");
    if (opts.suite != "all" && opts.suite != "liquid" && opts.suite != "oxygen" && opts.suite != "phase" &&
        opts.suite != "lighting" && opts.suite != "adapt" && opts.suite != "benchmark" &&
        opts.suite != "realtime" && opts.suite != "regrid" && opts.suite != "collider" &&
        opts.suite != "control" && opts.suite != "optics" && opts.suite != "controls" && opts.suite != "switch")
        throw std::runtime_error("Unknown acceptance suite: " + opts.suite);
    if (opts.quality != "live" && opts.quality != "cinema")
        throw std::runtime_error("Use --quality live or cinema");
    if (opts.resolution != 0 && opts.resolution != 128 && opts.resolution != 192 && opts.resolution != 256 &&
        opts.resolution != 384)
        throw std::runtime_error("Use --gas-size 128, 192, 256 or 384");
    if (opts.particles != 0 && opts.particles != 1048576 && opts.particles != 2097152 &&
        opts.particles != 4194304 && opts.particles != 8388608)
        throw std::runtime_error("Use a power-of-two particle budget from 1048576 to 8388608");
    if (automated && !opts.recording) {
        csv.open(opts.folder / "timings.csv");
        csv.exceptions(std::ios::badbit | std::ios::failbit);
        csv << "frame,scene,wall_ms,gpu_ms,width,height,bytes";
        for (auto name : timings)
            csv << "," << name;
        csv << ",present_ms,valid,heap_usage,heap_budget,primary,white_particles,bricks,liquid_steps,gas_steps,"
               "invalid,overflow,step_s,projections,tile_fallback,gas_size\n";
    }
}
void App::select(int id) {
    auto preset = catalog[id];
    ctl.oxygen = ctl.fuel = ctl.pilot = ctl.emit = true;
    ctl.scenario = id;
    ctl.debug = 0;
    ctl.wind = id == Wake ? 26.f : 0.f;
    ctl.emissionGain = id == Candle ? 1.35f : id == Torch ? .89f : id == PoolFire ? .38f : .77f;
    ctl.burnRate = id == Torch ? 2.6f : 3.7f;
    ctl.lift = id == Wake ? .32f : id == Candle ? .65f : 1.25f;
    ctl.azimuth = id == Smoke ? .45f : .91f;
    ctl.extinction = id == Smoke ? .48f : id == Room ? 1.75f : 1.f;
    ctl.smokeYield = id == Room ? .56f : id == Torch ? .063f : id == Candle ? .022f : .125f;
    ctl.vort = id == Candle ? 4.f : 14.f;
    ctl.turbulent = id == Candle ? .75f : 4.5f;
    ctl.foam = id == Quench ? .38f : id == Falls || id == River || id == Tap ? .49f : 1.f;
    ctl.stage = preset.stage;
    ctl.sun = ctl.stage == 1 ? -2.25f : -.87f;
    setFluid(id == Pour ? 3 : id == OilFire ? 2 : 0);
    ctl.rebuild = true;
    ctl.reset = true;
    camera = Camera{};
    camera.target.y = preset.height;
    camera.yaw = preset.yaw;
    camera.pitch = preset.pitch;
    camera.focus = camera.distance = preset.distance;
}
void App::quality(bool high) {
    ctl.cinema = high;
    ctl.particleLevel = high ? 2 : 0;
    ctl.linear = high;
    ctl.multiRate = high && !opts.fullSteps;
    ctl.resolution = high ? 256 : 192;
    ctl.gasCfl = ctl.multiRate ? 5.85f : 3.85f;
    ctl.volumeScale = 2;
    ctl.particleRatio = ctl.scale = 1;
    ctl.rebuild = true;
    ctl.reduced = false;
}
void App::reload() {
    std::cout << "Loading scene " << catalog[ctl.scenario].key << " frame " << frame << std::endl;
    // begin() waited for presentation, which can lag simulation by one frame.
    // Collect the last simulation before replacing its resources and counters.
    if (frame) {
        Work& prior = queue.frames[(frame - 1) & 1];
        benchmark(prior);
        prior.serial = 0;
        queue.counters.fill(0);
    }
    cfg.water = catalog[ctl.scenario].water != 0;
    cfg.gas = catalog[ctl.scenario].gas != 0;
    world.load(opts, ctl.stage, ctl.scenario);
    for (;;) {
        cfg.gridScale = ctl.cinema ? 2 : 1;
        cfg.W = ctl.cinema ? 2560 : 1920;
        cfg.H = ctl.cinema ? 1440 : 1080;
        cfg.particleCount = 1048576 << ctl.particleLevel;
        cfg.gasSize = ctl.resolution;
        try {
            device.prepare(cfg, world);
            break;
        } catch (const CapacityError& e) {
            if (automated || ctl.reduced)
                throw;
            std::cerr << e.what() << std::endl;
            quality(false);
            ctl.resolution = 128;
            ctl.reduced = true;
        }
    }
    avgTotal = 0;
    times.fill(0);
    lastAdjustment = frame;
    skipUntil = frame + 30;
    memoryBudget();
    ctl.rebuild = false;
    ctl.reset = true;
    first = true;
}
namespace {
float radicalInverse(uint i, uint base) {
    float v = 0, f = 1.f;
    while (i) {
        f /= base;
        v += f * (i % base);
        i /= base;
    }
    return v;
}
vec3 axis(const Camera& c) {
    return {std::sin(c.yaw) * std::cos(c.pitch), std::sin(c.pitch), std::cos(c.yaw) * std::cos(c.pitch)};
}
constexpr ImVec4 accent{.28f, .89f, .79f, 1}, muted{.56f, .65f, .74f, 1};
} // namespace
void App::constants() {
    auto& u = params;
    u.oldEye = u.eye;
    u.oldRight = u.right;
    u.oldUp = u.up;
    u.oldForward = u.forward;
    u.oldRight.w = float(pixels.x) / cfg.W;
    u.oldUp.w = float(pixels.y) / cfg.H;
    ivec2 next = ivec2(std::round(cfg.W * ctl.scale / 16) * 16, std::round(cfg.H * ctl.scale / 8) * 8);
    next = min(next, ivec2(cfg.W, cfg.H));
    if (next != pixels || ctl.reset)
        first = true;
    pixels = next;
    if (ctl.reset) {
        simFrame = 0;
        time = 0;
        tick = 0;
    }
    bool fixed = (automated && opts.suite != "realtime") || opts.fixed || ctl.single;
    step = (!ctl.paused || ctl.single) && !ctl.reset;
    dt = step ? (fixed ? 1.f / opts.rate : std::clamp(ImGui::GetIO().DeltaTime, .0001f, 1.f / 30)) * ctl.speed
              : 0;
    float halfFov = std::tan(glm::radians(camera.fov * .5f));
    vec3 f = -axis(camera);
    vec3 r = normalize(cross(f, vec3(0, 1, 0)));
    vec3 up = cross(r, f);
    u.eye = vec4(camera.target - camera.distance * f, 1);
    u.forward = vec4(f, camera.focus);
    u.right = vec4(r * halfFov * (float(cfg.W) / cfg.H), 0);
    u.up = vec4(up * halfFov, camera.aperture);
    auto daylight = ctl.stage == 1;
    auto dark = ctl.stage == 2;
    float a = ctl.sun;
    u.sun = vec4(normalize(vec3(std::sin(a), ctl.azimuth, -std::cos(a))), 1);
    u.sunColor = vec4((daylight ? vec3(4.8f, 4.22f, 3.4f)
                       : dark   ? vec3(.048f, .066f, .115f)
                                : vec3(1.1f, 1.13f, 1.25f)),
                      ctl.ambient);
    u.point = vec4(87, 36, 59, 1);
    u.pointColor = vec4((dark ? vec3(170, 50, 26) : vec3(530, 410, 322)), 1);
    u.panel = vec4(13, 69, 25, 18);
    u.panelColor = vec4(dark ? vec3(145, 209, 307) : daylight ? vec3(90, 98, 113) : vec3(3200, 3600, 4100), 1);
    u.sizes = {pixels, tick, first ? 0 : 1};
    u.scene = {ctl.scenario, ctl.stage, int(cfg.water), int(cfg.gas)};
    u.options = {int(world.nodes.size()), ctl.debug, int(world.triangles.size()), ctl.medium};
    u.features.x = (ctl.taa ? 1 : 0) | (ctl.ae ? 2 : 0) | (ctl.glow ? 4 : 0) | (ctl.shadows ? 8 : 0) |
                   (camera.aperture > 0 ? 32 : 0);
    u.exposure = {std::exp2(ctl.ev) * (dark ? .63f : 1.f), ctl.bloom, ctl.scale, ctl.history};
    uint index = uint(tick % 32) + 1;
    vec2 jitter = ctl.taa ? vec2(radicalInverse(index, 2), radicalInverse(index, 3)) - .5f : vec2(0);
    u.film = vec4(jitter, time + dt, fixed ? 1.f / opts.rate : std::min(ImGui::GetIO().DeltaTime, .1f));
    u.pointer = pointer;
    u.impulse = drag;
    liquidConstants();
    gasConstants();
    phaseConstants();
}
void App::input() {
    auto& io = ImGui::GetIO();
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_C, false))
            ctl.coupling = !ctl.coupling;
        if (ImGui::IsKeyPressed(ImGuiKey_I, false))
            ctl.pilot = !ctl.pilot;
        if (ImGui::IsKeyPressed(ImGuiKey_G, false))
            ctl.emit = !ctl.emit;
        if (ImGui::IsKeyPressed(ImGuiKey_H, false))
            ctl.heater = !ctl.heater;
        if (ImGui::IsKeyPressed(ImGuiKey_O, false))
            ctl.oxygen = !ctl.oxygen;
        if (ImGui::IsKeyPressed(ImGuiKey_Tab, false))
            ctl.show = !ctl.show;
        if (ImGui::IsKeyPressed(ImGuiKey_F1, false))
            ctl.classic = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false))
            ctl.paused = !ctl.paused;
        if (ImGui::IsKeyPressed(ImGuiKey_N)) {
            ctl.single = true;
            ctl.paused = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false))
            ctl.reset = true;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false))
            select((ctl.scenario + Count - 1) % Count);
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false))
            select((ctl.scenario + 1) % Count);
        if (ImGui::IsKeyPressed(ImGuiKey_F, false))
            camera.free = !camera.free;
    }
    if (ctl.rebuild)
        return;
    vec3 eye = camera.target + camera.distance * axis(camera);
    if (camera.orbit)
        camera.yaw += .19f * (automated ? 1.f / 60 : io.DeltaTime);
    float h = std::max(1.f, io.DisplaySize.y);
    pointer.w = 0;
    drag = vec4(0);
    if (!io.WantCaptureMouse) {
        if (io.MouseDown[0]) {
            camera.yaw -= 3.7f * io.MouseDelta.x / h;
            camera.pitch = std::clamp(camera.pitch + 3.3f * io.MouseDelta.y / h, -1.48f, 1.48f);
            camera.orbit = false;
        }
        if (camera.free)
            eye -= axis(camera) * io.MouseWheel * 3.f;
        else
            camera.distance = std::clamp(camera.distance * std::exp(-.09f * io.MouseWheel), 7.f, 360.f);
        if (io.MouseDown[1]) {
            float panel = ctl.show ? 322.f : 0;
            float viewHeight = std::max(h, (io.DisplaySize.x - panel) * cfg.H / cfg.W);
            float scale = 2.f * std::tan(glm::radians(camera.fov * .5f)) * camera.distance / viewHeight;
            vec3 n = -axis(camera), r = normalize(cross(n, vec3(0, 1, 0))), up = cross(r, n);
            pointer = vec4(camera.target + scale * (r * (io.MousePos.x - (io.DisplaySize.x + panel) * .5f) -
                                                    up * (io.MousePos.y - h * .5f)),
                           1);
            drag = vec4((r * io.MouseDelta.x - up * io.MouseDelta.y) * scale, 0);
        }
    }
    if (camera.free && !io.WantTextInput) {
        auto key = [](ImGuiKey k) { return float(ImGui::IsKeyDown(k)); };
        vec3 n = -axis(camera), r = normalize(cross(n, vec3(0, 1, 0)));
        eye += (n * (key(ImGuiKey_W) - key(ImGuiKey_S)) + r * (key(ImGuiKey_D) - key(ImGuiKey_A)) +
                vec3(0, key(ImGuiKey_E) - key(ImGuiKey_Q), 0)) *
               std::min(io.DeltaTime, .05f) * (io.KeyShift ? 92.f : 32.f);
        camera.target = eye + camera.distance * n;
    }
}
void App::draw() {
    auto& io = ImGui::GetIO();
    ImVec2 size = io.DisplaySize;
    float panel = ctl.show ? 322.f : 0;
    auto* canvas = ImGui::GetBackgroundDrawList();
    float ratio = ((size.x - panel) / size.y) / (float(cfg.W) / cfg.H);
    ImVec2 crop = {std::max(0.f, .5f - .5f * ratio), std::max(0.f, .5f - .5f / ratio)};
    float x = float(outputSize.x) / cfg.W, y = float(outputSize.y) / cfg.H;
    canvas->AddImage((ImTextureID)device.output[outputIndex], {panel, 0}, size, {crop.x * x, crop.y * y},
                     {(1 - crop.x) * x, (1 - crop.y) * y});
    if (!ctl.show)
        return;
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({panel, size.y});
    ImGui::Begin("Studio", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
    auto& fonts = io.Fonts->Fonts;
    ImGui::PushFont(fonts[1]);
    ImGui::TextUnformatted("Fluid Lab");
    ImGui::SameLine(168);
    ImGui::TextColored(accent, "STUDIO");
    ImGui::PopFont();
    ImGui::TextColored(muted, "%s    /    %d x %d", device.rt ? "RAY QUERY" : "BVH", pixels.x, pixels.y);
    ImGui::Spacing();
    ImGui::Separator();
    if (ctl.reduced)
        ImGui::TextColored(ImVec4(1, .54f, .17f, 1), "显存不足，已切换至轻量配置");
    ImGui::TextColored(accent, "实验场景");
    ImGui::SetNextItemWidth(-1);
    const bool switching = automated && opts.suite == "switch";
    if (ImGui::BeginCombo("##scene", catalog[ctl.scenario].title)) {
        for (int i = 0; i < Count; i++) {
            if (ImGui::Selectable(catalog[i].title, i == ctl.scenario)) {
                std::cout << "Scene menu " << catalog[ctl.scenario].key << " -> " << catalog[i].key
                          << " frame " << frame << std::endl;
                requestedScene = i;
            }
            if (switching)
                testSceneMenu(i);
        }
        ImGui::EndCombo();
    } else if (switching)
        testSceneMenu(-1);
    if (ImGui::Button(ctl.paused ? "继续" : "暂停", {85, 30}))
        ctl.paused = !ctl.paused;
    ImGui::SameLine();
    if (ImGui::Button("单步", {84, 30})) {
        ctl.paused = true;
        ctl.single = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("重置", {85, 30}))
        ctl.reset = true;
    ImGui::BeginChild("settings", ImVec2(0, -98), ImGuiChildFlags_None,
                      ImGuiWindowFlags_AlwaysVerticalScrollbar);
    ImGui::PushItemWidth(145);
    slider("时间倍率", &ctl.speed, .10f, 1.5f, "%.2f");
    const char* stages[] = {"摄影棚", "阳光庭院", "工业空间"};
    if (ImGui::Combo("光照环境", &ctl.stage, stages, 3)) {
        ctl.rebuild = true;
        ctl.sun = ctl.stage == 1 ? -2.25f : -.87f;
    }
    const char* views[] = {"综合渲染", "场景深度", "几何法线",   "方向光阴影", "水面法线", "光学厚度",
                           "池底焦散", "白水粒子", "烟尘密度",   "气体温度",   "氧气消耗", "燃烧速率",
                           "蒸汽密度", "液体温度", "湿润与炭化", "蒸发与冷凝"};
    if (ImGui::Combo("诊断视图", &ctl.debug, views, IM_ARRAYSIZE(views)))
        first = true;
    ImGui::Spacing();
    performancePanel();
    phasePanel();
    liquidPanel();
    gasPanel();
    if (ImGui::CollapsingHeader("光照与摄影")) {
        slider("太阳方向", &ctl.sun, -3.14f, 3.14f);
        slider("环境光", &ctl.ambient, 0, 3);
        slider("曝光补偿", &ctl.ev, -3, 3, "%.1f EV");
        slider("辉光", &ctl.bloom, 0, .8f);
        slider("视野", &camera.fov, 20, 80, "%.0f");
        slider("焦距平面", &camera.focus, 4, 300, "%.1f");
        slider("光圈", &camera.aperture, 0, 20);
        ImGui::Checkbox("自动曝光", &ctl.ae);
        ImGui::SameLine(155);
        ImGui::Checkbox("时域抗锯齿", &ctl.taa);
        ImGui::Checkbox("软阴影", &ctl.shadows);
        ImGui::SameLine(155);
        ImGui::Checkbox("辉光##on", &ctl.glow);
        ImGui::Checkbox("自动环绕", &camera.orbit);
        ImGui::SameLine(155);
        ImGui::Checkbox("自由相机 F", &camera.free);
    }
    ImGui::PopItemWidth();
    if (ImGui::CollapsingHeader("阶段计时")) {
        for (int i = 0; i < Groups; i++) {
            ImGui::Text("%s", timings[i]);
            ImGui::SameLine(212);
            ImGui::Text("%.3f", times[i]);
        }
    }
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::TextColored(accent, "GPU %.2f ms   ·   %.0f FPS", avgTotal, io.Framerate);
    ImGui::TextColored(muted, "%.1f MiB   ·   %.2f s", device.allocated / 1048576., time);
    ImGui::TextColored(muted, "左键旋转    滚轮缩放    右键交互");
    ImGui::TextColored(muted, "方向键切换    Tab 隐藏    F1 经典版");
    ImGui::End();
}
void App::mark(Group i) { queue.stamp(queue.frames[frame & 1], i + 1); }
void App::dispatch() {
    device.bind(params);
    if (ctl.reset)
        device.run("prefilter", {32, 16, 8});
    if (ctl.reset)
        initSolid();
    mark(Setup);
    liquidStep();
    whitewater();
    mark(Secondary);
    gasStep();
    mark(GasStep);
    if (ctl.shadows)
        device.run("shadow", {128, 128, 1}, {}, true);
    gasLight();
    mark(Lighting);
    ivec3 screen(blocks(pixels.x, 8), blocks(pixels.y, 8), 1);
    device.run("geometry", screen, {}, true);
    mark(Scene);
    surface();
    gasRender();
    device.run("resolve", screen);
    device.run("reduce", {1, 1, 1});
    if (ctl.glow)
        device.run("bloom", {blocks(pixels.x / 4, 8), blocks(pixels.y / 4, 8), 1});
    device.run((tick & 1) ? "displayB" : "displayA", screen);
    mark(Post);
}
void App::verify(bool value, std::string_view message) {
    std::cout << message << (value ? " PASS" : " FAIL") << std::endl;
    if (!value)
        failures++;
}
// Drive the actual combo using its item rectangles, including clipped rows.
void App::testSceneMenu(int row) {
    const int phase = frame % 12;
    const int target = ((frame / 12 + 1) * 8) % Count;
    if (phase == 10 && ctl.scenario != target)
        throw std::runtime_error("Scene dropdown missed " + std::string(catalog[target].key));
    if (row >= 0 && row != target)
        return;
    if (row == target && phase == 4)
        ImGui::SetScrollHereY();
    const int down = row < 0 ? 1 : 6;
    if (phase == down || phase == down + 1) {
        auto p = ImGui::GetItemRectMin(), q = ImGui::GetItemRectMax();
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent((p.x + q.x) * .5f, (p.y + q.y) * .5f);
        io.AddMouseButtonEvent(0, phase == down);
    }
}
void App::test() {
    capture = opts.recording ? (frame % 2 == 0) : (frame == 0 || frame == 12 || frame == 45 || frame == 119);
    if (opts.suite == "benchmark" || opts.suite == "realtime" || opts.suite == "switch")
        capture = false;
    if (opts.suite == "adapt") {
        ctl.adaptive = true;
        ctl.particleRatio = frame < 98 ? .68f : 1.f;
        capture = frame == 0 || frame == 94 || frame == 168;
    }
    if (opts.suite == "oxygen") {
        if (frame == 101)
            ctl.oxygen = false;
        if (frame == 131)
            ctl.oxygen = true;
        capture = frame == 100 || frame == 126 || frame == 178;
    }
    if (opts.suite == "regrid") {
        ctl.fuel = !(frame >= 89 && frame <= 94) && !(frame >= 140 && frame <= 145);
        capture = frame == 0 || frame == 89 || frame == 90 || frame == 93 || frame == 140 || frame == 141 ||
                  frame == 145 || frame == 198;
    }
    if (opts.suite == "control") {
        ctl.coupling = false;
        capture = frame == 0 || frame == 93 || frame == 220;
    }
    if (opts.suite == "optics") {
        capture = frame == 0 || frame == 24 || frame == 40 || frame == 74 || frame == 98 || frame == 127 ||
                  frame == 160;
        if (frame == 25) {
            ctl.debug = 6;
            first = true;
        }
        if (frame == 41) {
            ctl.debug = 0;
            camera.target = {48, 14, 32};
            camera.distance = 5;
            camera.pitch = -.68f;
            camera.yaw = .3f;
            first = true;
        }
        if (frame == 75) {
            camera.target = {48, 18, 32};
            camera.distance = 120;
            camera.pitch = .25f;
            ctl.surface = 2;
            first = true;
        }
        if (frame == 99) {
            ctl.surface = 0;
            first = true;
        }
        if (frame == 128) {
            ctl.surface = 1;
            ctl.debug = 7;
            first = true;
        }
        if (frame >= 128) {
            pointer = {48, 20, 32, 1};
            drag = {.05, .12, 0, 0};
        }
    }
    if (opts.suite == "controls") {
        capture = frame == 0 || frame == 10 || frame == 15 || frame == 21 || frame == 26 || frame == 46 ||
                  frame == 70 || frame == 105 || frame == 130 || frame == 165 || frame == 190;
        auto press = [&](int at, ImGuiKey key) {
            if (frame == at || frame == at + 1)
                ImGui::GetIO().AddKeyEvent(key, frame == at);
        };
        press(11, ImGuiKey_Space);
        press(16, ImGuiKey_N);
        press(22, ImGuiKey_Space);
        press(71, ImGuiKey_H);
        press(71, ImGuiKey_R);
        if (frame == 22)
            ctl.scale = .64f;
        if (frame == 27) {
            quality(true);
            select(Candle);
        }
        if (frame == 48) {
            quality(false);
            select(Boil);
        }
        if (frame == 106) {
            ctl.heater = true;
            select(Showcase);
        }
        if (frame == 131) {
            select(Crate);
        }
        if (frame == 166) {
            select(Dam);
            ctl.method = 0;
        }
    }
    if (opts.suite == "phase") {
        if (frame == 246 && ctl.scenario == Quench)
            ctl.emit = false;
        capture = frame == 0 || frame == 45 || frame == 93 || frame == 122 || frame == 145 || frame == 178 ||
                  frame == 220 || frame == 260 || frame == 325 || frame == 418 || frame == 540 ||
                  frame == 660 || frame == 780;
    }
    if (opts.suite == "liquid")
        capture = frame == 0 || frame == 1 || frame == 18 || frame == 34 || frame == 44 || frame == 68 ||
                  frame == 90 || frame == 119 || frame == 179 || frame == 239;
    if (opts.recording) {
        camera.orbit = !opts.stationary;
        capture = frame % 2 == 0;
    }
    if (opts.suite == "lighting") {
        if (frame == 15 || frame == 30) {
            ctl.stage = frame / 15;
            ctl.sun = ctl.stage == 1 ? -2.25f : -.87f;
            ctl.rebuild = true;
        }
        if (frame == 13 || frame == 28 || frame == 43)
            capture = true;
    }
}
void App::inspect() {
    if (capture && !opts.recording) {
        if (opts.suite == "controls") {
            if (frame == 15)
                verify(simFrame == 10, "pause holds simulation");
            if (frame == 21)
                verify(simFrame == 11, "single step advances once");
            if (frame == 26)
                verify(pixels.x < cfg.W, "dynamic resolution changes target size");
            if (frame == 46)
                verify(cfg.W == 2560 && cfg.H == 1440 && cfg.gasSize == 256, "cinema quality switch");
            if (frame == 70)
                verify(cfg.W == 1920 && cfg.H == 1080 && cfg.gasSize == 192, "live quality restored");
            if (frame == 105)
                verify(!ctl.heater && stats()[kEvaporation] == 0, "heater-off control has no boil-off");
        }
        if (opts.suite == "optics" && frame == 74)
            verify(params.eye.y < 18.f && params.eye.y > 0, "underwater camera");
        if (cfg.water)
            inspectLiquid();
        if (cfg.gas)
            inspectGas();
        if (cfg.water && cfg.gas)
            inspectPhase();
        auto values = stats();
        float ev;
        std::memcpy(&ev, values + kExposureBits, sizeof ev);
        verify(values[kInvalid] == 0 && std::isfinite(ev) && ev > 0, "finite linear HDR and exposure");
    }
}
int App::loop() {
    int count = opts.frames ? opts.frames : opts.recording ? 600 : 120;
    while (!glfwWindowShouldClose(gpu.window)) {
        glfwPollEvents();
        if (glfwGetKey(gpu.window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
            break;
        if (!gpu.begin())
            continue;
        completed(glfwGetTime());
        Work& w = queue.frames[frame & 1];
        if (w.serial)
            benchmark(w);
        // The dropdown is drawn after submission. Apply its selection only
        // at the next frame boundary, before recording any simulation work.
        if (requestedScene >= 0) {
            select(requestedScene);
            requestedScene = -1;
        }
        if (automated)
            test();
        ImGui::NewFrame();
        if (!automated || opts.suite == "controls" || opts.suite == "switch")
            input();
        else if (camera.orbit)
            camera.yaw += .105f / 60;
        if (ctl.rebuild)
            reload();
        constants();
        if (opts.suite == "switch" && frame && ctl.reset)
            verify(std::all_of(queue.counters.begin(), queue.counters.end(), [](uint v) { return v == 0; }),
                   "new scene starts without previous GPU feedback");
        if (capture || ctl.reset)
            skipUntil = std::max(skipUntil, frame + 3);
        w.instrumented = frame < skipUntil;
        w.scene = ctl.scenario;
        w.serial = frame + 1;
        w.steps = cfg.water ? substeps : 0;
        w.projections = cfg.water ? gridSteps : 0;
        w.step = dt;
        w.gasSteps = cfg.gas ? ctl.gasSteps : 0;
        w.resolution = cfg.gas ? params.smoke.x : 0;
        w.bytes = device.allocated;
        w.size = pixels;
        queue.begin(w);
        dispatch();
        queue.submit(w);
        // Captures and history resets present the exact requested frame.
        // At steady state the graphics fence protects reuse of slot N-2.
        bool overlap = queue.timeline && !first && !capture && !ctl.paused && !ctl.single;
        outputIndex = (tick - int(overlap)) & 1;
        auto& visible = overlap ? queue.frames[(frame + 1) & 1] : w;
        outputSize = visible.size;
        ctl.single = ctl.reset = first = false;
        draw();
        fs::path output;
        if (capture)
            output = opts.folder / ((opts.recording ? "take-" : "frame-") +
                                    std::to_string(opts.recording ? frame / 2 : frame) + ".ppm");
        gpu.finish(output, queue.timeline, visible.serial);
        if (!tick)
            std::cout << "Presented scene " << catalog[ctl.scenario].key << " frame " << frame << std::endl;
        if (capture) {
            queue.feedback(w);
            inspect();
        }
        if (step) {
            time += dt;
            ++simFrame;
        }
        tick++;
        frame++;
        if (ctl.classic || ((automated || opts.frames) && frame >= count))
            break;
    }
    gpu.wait();
    completed(glfwGetTime());
    for (int i = std::max(0, frame - 2); i < frame; i++)
        if (queue.frames[i & 1].serial)
            benchmark(queue.frames[i & 1]);
    if (ctl.classic)
        return -1;
    if (automated && frame != count)
        throw std::runtime_error("Studio acceptance interrupted");
    if (automated) {
        std::cout << "peaks primary " << peakParticles << " secondary " << peakSecondary << " bricks "
                  << peakPages << " heap MiB " << (maxUsage / 1048576.) << " bad " << invalid << " overflows "
                  << overflow << std::endl;
        verify(!invalid && !overflow, "all-frame finite and capacity checks");
        if (!wallTimes.empty()) {
            auto summary = [](std::vector<double>& data) {
                std::sort(data.begin(), data.end());
                std::cout << " avg " << std::accumulate(data.begin(), data.end(), 0.) / data.size() << " p95 "
                          << data[(data.size() * 95 - 1) / 100];
            };
            std::cout << "frames " << frame << " sampled " << wallTimes.size() << " wall";
            summary(wallTimes);
            std::cout << " GPU";
            summary(gpuTimes);
            std::cout << std::endl;
        }
    }
    return failures ? 2 : 0;
}
int run(Gpu& gpu, const fs::path& path, const Options& opts) {
    int result;
    {
        App app(gpu, path, opts);
        result = app.loop();
    }
    if (result == -1 && !gpu.errors)
        return result;
    std::cout << "errors " << gpu.errors << " warnings " << gpu.warnings << " status " << result << std::endl;
    return gpu.errors ? 1 : result;
}
} // namespace studio
