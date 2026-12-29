#include "app.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
namespace studio {
namespace {
struct Medium {
    const char* name;
    vec3 transmission;
    float viscosity, tension, ior, scatter;
};
constexpr Medium media[] = {{"清水", {.68f, .93f, .978f}, .08f, .20f, 1.333f, .012f},
                            {"牛奶", {.95f, .92f, .81f}, 1.6f, .17f, 1.35f, .58f},
                            {"食用油", {.97f, .83f, .39f}, 7.f, .12f, 1.47f, .052f},
                            {"蜂蜜", {.86f, .45f, .074f}, 72.f, .41f, 1.49f, .075f},
                            {"泥浆", {.38f, .18f, .081f}, 28.f, .075f, 1.41f, .46f}};
} // namespace
void App::setFluid(int i) {
    ctl.medium = i;
    ctl.viscosity = media[i].viscosity;
    ctl.tension = media[i].tension;
}
void App::liquidPanel() {
    if (!cfg.water)
        return;
    if (ImGui::CollapsingHeader("液体与自由表面", ImGuiTreeNodeFlags_DefaultOpen)) {
        const char* algorithms[] = {"FLIP / PIC", "APIC"};
        ImGui::Combo("速度传递", &ctl.method, algorithms, 2);
        ImGui::Checkbox("线性权重", &ctl.linear);
        ImGui::SameLine(144);
        ImGui::Checkbox("轨迹子步", &ctl.multiRate);
        if (ImGui::BeginCombo("液体", media[ctl.medium].name)) {
            for (int i = 0; i < 5; i++)
                if (ImGui::Selectable(media[i].name, i == ctl.medium))
                    setFluid(i);
            ImGui::EndCombo();
        }
        const char* types[] = {"屏幕空间", "三维网格", "距离场"};
        ImGui::Combo("重建", &ctl.surface, types, 3);
        if (!ctl.method)
            slider("FLIP 比例", &ctl.blend, 0, 1);
        slider("运动黏度", &ctl.viscosity, .01f, 120.f, "%.2f", ImGuiSliderFlags_Logarithmic);
        slider("表面张力", &ctl.tension, 0, 2);
        slider("多重网格周期", &ctl.cycles, 1, 3);
        slider("CFL 限制", &ctl.cfl, .55f, 3.f);
        ImGui::Checkbox("重采样", &ctl.resample);
        bool continuous = ctl.scenario == Tap || ctl.scenario == Falls || ctl.scenario == Wheel ||
                          ctl.scenario == River || ctl.scenario == Pour || ctl.scenario == Quench;
        if (continuous) {
            ImGui::SameLine();
            ImGui::Checkbox("入流", &ctl.emit);
            ImGui::SameLine();
            ImGui::Checkbox("排水", &ctl.drain);
        }
        ImGui::Checkbox("白水效果", &ctl.whitewater);
        if (ctl.scenario == Wheel) {
            slider("电机扭矩", &ctl.motor, 0, 8);
            slider("转速", &ctl.rotation, -4, 4);
        }
        if (ctl.scenario == Crate && slider("相对密度", &ctl.bodyDensity, .1f, 1.5f))
            ctl.reset = true;
        if (continuous)
            slider("流量", &ctl.flowRate, 0, 2);
        if (ctl.whitewater) {
            slider("发泡强度", &ctl.foam, .1f, 3.f);
            ImGui::Text("飞沫 %u   泡沫 %u", stats()[kSpray], stats()[kFoam]);
            ImGui::Text("气泡 %u   水雾 %u", stats()[kBubble], stats()[kMist]);
        }
        ImGui::TextColored(ImVec4(.6f, .78f, .81f, 1), "%u 粒子    %d 子步    %.1f 单位/s", stats()[kLive],
                           substeps, maxSpeed);
    }
}
void App::liquidConstants() {
    auto& u = params;
    auto& m = media[ctl.medium];
    int unit = cfg.water ? (cfg.gridScale == 2 ? (cfg.particleCount > 4194304 ? 4 : 3) : 2) : cfg.gas ? 2 : 0;
    u.features.z = cfg.gridScale == 2 ? 4 : 2;
    u.grid = ivec4(unit ? ivec3(48, 40, 32) * unit : ivec3(4), cfg.particleCount);
    float h = unit ? 2.f / unit : 1.f;
    maxSpeed = ctl.reset ? 0.f : std::bit_cast<float>(stats()[kMaxSpeedBits]);
    substeps =
        cfg.water
            ? std::clamp(int(std::ceil(dt * (std::clamp(maxSpeed, 0.f, 190.f) + 157.f * dt) / (h * ctl.cfl))),
                         1, 10)
            : 1;
    // A fixed upper bound for projection interval, separate from the CFL
    // bound for particle movement. Contacts are tested at each RK2 step.
    gridSteps = ctl.multiRate ? std::clamp(int(std::ceil(dt * 60.f - .0001f)), 1, substeps) : substeps;
    int travelSteps = blocks(substeps, gridSteps);
    substeps = travelSteps * gridSteps;
    u.sim = {ctl.method, ctl.surface, substeps, simFrame};
    u.capacity = {int(cfg.particleCount * (ctl.adaptive ? ctl.particleRatio : 1.f)), int(ctl.adaptive),
                  int(ctl.linear), travelSteps};
    u.flags = {int(ctl.resample), int(ctl.emit), int(ctl.drain), 0};
    u.water = {h, ctl.tension, ctl.viscosity, ctl.blend};
    u.optics = {m.ior, m.scatter, 1, 1};
    u.color = vec4(m.transmission, 1);
    u.white = vec4(ctl.whitewater ? ctl.foam : 0, ctl.emission, cfg.gridScale == 2 ? 1000000.f : 300000.f, dt);
    u.body = {ctl.motor, ctl.rotation, ctl.flowRate, ctl.bodyDensity};
    u.emitter = {48, 53.75f, 32, ctl.scenario == Pour ? 2.35f : 1.92f};
    u.emitter2 = {0, 0, 0, 0};
    u.drain = {48, .82f, 32, ctl.scenario == Quench ? 18.f : 0.f};
    if (ctl.scenario == Falls) {
        u.emitter = {38, 64, 9.6f, 7.1f};
        u.emitter2 = {56, 59, 9.6f, 7.1f};
    } else if (ctl.scenario == Quench) {
        u.emitter = {4, 28, 46, 4.6f};
    } else if (ctl.scenario == River || ctl.scenario == Wheel) {
        u.emitter = {.5f, 10, 18, 7.5f};
        u.emitter2 = {.5f, 10, 46, 7.5f};
    }
}
ivec3 App::gridDispatch(int level) const {
    ivec3 n = ivec3(params.grid) >> level;
    return {blocks(n.x, 8), blocks(n.y, 8), blocks(n.z, 4)};
}
void App::initSolid() {
    auto n = params.grid;
    auto& d = device;
    d.fill(state);
    d.fill(transactions);
    d.fill(solidBins, ~0u);
    d.clear(thermal);
    d.clear(filmWater);
    d.clear(phaseMass);
    d.clear(phaseForce);
    d.fill(depositMass);
    d.fill(account);
    d.fill(surfaceBudget);
    d.sync();
    d.run("bodyReset", {1, 1, 1});
    if (world.colliders)
        d.run("voxelize", {blocks(int(world.triangles.size()), 64), 1, 1});
    d.run("signDistance", {blocks(n.y * n.z, 64), 1, 1});
    if (cfg.water) {
        d.fill(diffuse);
        d.clear(p0);
        d.clear(rawMAC);
        d.clear(fluidData);
        d.clear(mac);
        d.sync();
        d.run("seedParticles", {blocks(n.w, 256), 1, 1});
    }
}
void App::liquidStep() {
    auto& d = device;
    auto grid = params.grid;
    auto tiles = ivec3(grid) / 4;
    auto group = gridDispatch();
    ivec3 points(blocks(grid.w, 256), 1, 1);
    if (cfg.water && (step || ctl.reset)) {
        for (int sub = 0; sub < gridSteps; sub++) {
            bool pack = cfg.gridScale == 2 && !cfg.gas && stats()[kLive] > uint(grid.w / 3);
            Push k{{0, int(pack), sub, gridSteps}, {dt / gridSteps, time + dt * (sub + 1) / gridSteps, 0, 0}};
            d.fill(acc);
            // Clear just the packed counters, never the ID payload.
            d.fill(tileList, 0, 0, size_t(tiles.x) * tiles.y * tiles.z * 4);
            d.fill(state, 0, offsetOf(kTileFallback), 4);
            d.fill(transactions, 0, 0, 8 * 4);
            d.fill(state, 0, offsetOf(kLive), 5 * 4);
            d.fill(state, 1, offsetOf(kGatherY), 2 * 4);
            d.sync();
            d.run("buildLists", points, k);
            d.run("deposit", tiles, k);
            d.run("normalizeMass", group, k);
            if (sub == 0)
                exchangeHeat();
            if (sub == 0)
                mark(Deposit);
            d.run("force", group, k);
            d.run("divergence", group, k);
            if (sub == 0)
                mark(Forces);
            if (step) {
                auto relax = [&](int level, int iterations) {
                    Push args = k;
                    args.work.x = level;
                    for (int j = 0; j < iterations; j++) {
                        args.work.y = j % 2;
                        d.run("relax", gridDispatch(level), args);
                    }
                };
                for (int cycle = 0; cycle < ctl.cycles; cycle++) {
                    for (int l = 0; l < 2; l++) {
                        relax(l, 4);
                        Push args = k;
                        args.work.x = l + 1;
                        d.run("restrictMG", gridDispatch(l + 1), args);
                    }
                    relax(2, 18);
                    for (int l = 1; l >= 0; l--) {
                        Push args = k;
                        args.work.x = l;
                        d.run("prolongMG", gridDispatch(l), args);
                        relax(l, 4);
                    }
                }
                d.run("project", group, k);
            }
            if (sub == 0)
                mark(PressureMG);
            if (step) {
                // Write dense particle ranges directly to the alternate
                // store. Small and coupled scenes keep stable particle IDs.
                d.indirect(pack ? "gatherPacked" : "gather", state, offsetOf(kGatherX), k);
                if (pack) {
                    d.swapParticles();
                    d.run("trimParticles", points, k);
                }
                d.run("spawn", {blocks(int(dt / gridSteps * 260000.f * grid.w / 1048576.f) + 256, 256), 1, 1},
                      k);
                d.run("bodyStep", {1, 1, 1}, k);
                if (ctl.adaptive && (tick & 1) && sub == gridSteps - 1 &&
                    stats()[kLive] > uint(params.capacity.x)) {
                    d.fill(state, 0, offsetOf(kMergeRequests), 2 * 4);
                    d.sync();
                    d.run("rebalance", tiles, k);
                }
            }
        }
    } else {
        if (!cfg.water && cfg.gas && (step || ctl.reset))
            exchangeHeat();
        mark(Deposit);
        mark(Forces);
        mark(PressureMG);
    }
    mark(Particles);
}

void App::inspectLiquid() {
    auto raw = device.read(particles, device.buffers[particles].bytes);
    struct Record {
        vec4 p, v, cx, cy, cz;
    };
    double mass = 0, heat = 0, energy = 0, center = 0;
    float lo = 96.f, hi = 0.f, peak = 0.f;
    ivec3 size = params.grid;
    std::vector<float> occupancy(size_t(size.x) * size.y * size.z);
    float inv = 1.f / params.water.x;
    double reference = 8. / (inv * inv * inv);
    uint badRecords = 0, active = 0, capped = 0, inColumn = 0;
    for (int i = 0; i < cfg.particleCount; i++) {
        Record p;
        std::memcpy(&p, raw.data() + size_t(i) * sizeof p, sizeof p);
        float m = p.p.w;
        if (m == 0)
            continue;
        ++active;
        if (opts.suite == "collider" && std::abs(p.p.x - 48) < 8.3f && std::abs(p.p.z - 32) < 6.2f &&
            p.p.y < 41.f)
            ++inColumn;
        mass += m;
        if (std::isfinite(m + p.p.x + p.p.y + p.p.z)) {
            ivec3 c = clamp(ivec3(vec3(p.p) * inv), ivec3(0), size - 1);
            occupancy[c.x + size.x * (c.y + size.y * c.z)] += m;
        }
        center += p.p.x * m;
        lo = std::min(lo, p.p.y);
        hi = std::max(hi, p.p.y);
        float speed = length(vec3(p.v));
        peak = std::max(peak, speed);
        if (speed > 189.99f)
            capped++;
        heat += p.v.w * m;
        energy += speed * speed * m;
        if (!std::isfinite(m + speed + p.p.x + p.p.y + p.p.z + p.v.w) || m < 0 ||
            any(lessThan(vec3(p.p), vec3(0))) || any(greaterThan(vec3(p.p), vec3(96, 80, 64))))
            badRecords++;
    }
    double dense = 0, volume = 0, maxDensity = 0;
    for (float cell : occupancy) {
        volume += std::min(reference, double(cell));
        dense += cell > 3 * reference ? cell : 0.;
        maxDensity = std::max(maxDensity, cell / reference);
    }
    std::cout << "occupancy " << frame << " capped volume ratio " << volume / std::max(1., mass)
              << " mass above triple density " << dense / std::max(1., mass) << " max " << maxDensity
              << " tile fallback " << stats()[kTileFallback] << std::endl;
    lastMass = mass;
    lastHeat = heat;
    if (frame == 0)
        initialMass = mass;
    std::cout << "liquid " << frame << " active " << active << " mass " << mass << " mean x "
              << center / std::max(mass, 1.) << " y " << lo << ".." << hi << " rms "
              << std::sqrt(energy / std::max(mass, 1.)) << " peak " << peak << " capped " << capped
              << " mean heat " << heat / std::max(mass, 1.) << " steps " << substeps << " projections "
              << gridSteps << std::endl;
    std::cout << "mesh vertices " << stats()[kVertexCount] << " overflow " << stats()[kMeshOverflow]
              << " diffuse " << stats()[kSpray] << "/" << stats()[kFoam] << "/" << stats()[kBubble] << "/"
              << stats()[kMist] << std::endl;
    if (ctl.surface == 1)
        verify(stats()[kMeshOverflow] == 0, "mesh capacity");
    verify(!badRecords && stats()[kInvalid] == 0, "liquid finite and bounded");
    if (opts.suite == "collider") {
        verify(!opts.model.empty() && world.colliders >= 12 && active > 1000 && inColumn == 0,
               "closed glTF collider excludes liquid");
        if (frame == 0)
            verify(active < cfg.particleCount * .97, "glTF displaced initial liquid");
    }
    if (opts.suite == "optics") {
        std::cout << "optical rays lit " << stats()[kLitPhotons] << " submerged " << stats()[kUnderwater]
                  << " TIR " << stats()[kInternalReflections] << std::endl;
        if (frame == 40)
            verify(stats()[kLitPhotons] > 1024, "photon paths reach pool");
        if (frame == 74)
            verify(stats()[kUnderwater] > 0 && stats()[kInternalReflections] > 0, "total internal reflection");
        if (frame == 160)
            verify(stats()[kSpray] + stats()[kFoam] + stats()[kBubble] + stats()[kMist] > 0,
                   "spray diagnostic populated");
    }
    if (opts.suite == "adapt") {
        if (frame == 94)
            verify(active < cfg.particleCount * .8, "adaptive particle coarsening");
        if (frame == 168)
            verify(active > cfg.particleCount * .93, "particle detail restored");
    }
    if (ctl.scenario == Dam && opts.model.empty() && initialMass > 0)
        verify(std::abs(mass - initialMass) < .5, "closed dam mass");
    if (ctl.scenario == Dam && frame == 0 && opts.model.empty())
        verify(mass > 1048576 * .99, "dam particle fill");
    if (ctl.scenario == Dam && ctl.resample && opts.model.empty() && mass > 1)
        verify(volume > .78 * mass && dense < .10 * mass, "dam density distribution");
    if (ctl.scenario == Dam && time + dt > .71f && time + dt < 2.08f && opts.model.empty()) {
        verify(center / std::max(mass, 1.) > 32., "dam front travels across tank");
        if (ctl.whitewater)
            verify(stats()[kSpray] + stats()[kFoam] + stats()[kBubble] + stats()[kMist] > 0 &&
                       stats()[kConverted] > 0,
                   "whitewater transitions");
    }
    if ((ctl.scenario == Tap || ctl.scenario == Pour || ctl.scenario == River || ctl.scenario == Falls) &&
        frame >= 45)
        verify(stats()[kInflow] > 0 && mass > 50, "emitter added liquid");
    if (ctl.scenario == Wheel || ctl.scenario == Crate) {
        auto bytes = device.read(obstacles, 80);
        vec4 data[5];
        std::memcpy(data, bytes.data(), sizeof data);
        std::cout << "body center " << data[0].x << " " << data[0].y << " " << data[0].z << " v "
                  << length(vec3(data[1])) << " angular " << length(vec3(data[3])) << " quaternion "
                  << length(data[2]) << std::endl;
        verify(std::abs(length(data[2]) - 1) < .001f && data[0].y > 0 && data[0].y < 80, "rigid transform");
        if (ctl.scenario == Wheel) {
            auto impulses = device.read(transactions, 6 * sizeof(int));
            int reacted[6];
            std::memcpy(reacted, impulses.data(), sizeof reacted);
            std::cout << "fluid torque " << reacted[5] / 8. << std::endl;
            quat current{data[2].w, data[2].x, data[2].y, data[2].z};
            rotationTravel += 2 * std::acos(std::clamp(std::abs(dot(current, previousBody)), 0.f, 1.f));
            previousBody = current;
            std::cout << "sampled paddle travel " << rotationTravel << " rad" << std::endl;
            if (simFrame >= 110 && ctl.motor > 0)
                verify(rotationTravel > .32f, "driven paddle rotation");
        }
        if (simFrame >= 110 && ctl.scenario == Crate)
            verify(data[0].y > 8.1 && data[0].y < 30, "buoyancy after drop");
    }
    if (step && mass > 100. && stats()[kLive] == 0)
        verify(stats()[kInflow] > 0, "first injection follows the empty-grid solve");
    if (step && mass > 100. && stats()[kLive] > 0) {
        auto dims = ivec3(params.grid);
        auto field = [&](Slot s) {
            return gpu.read(device.images[s].image.handle, VK_IMAGE_LAYOUT_GENERAL, dims.x, dims.y, 8, dims.z);
        };
        auto v = field(mac), rhs = field(rhs0);
        auto at = [](const auto& data, int i, int channel) {
            uint16_t h;
            std::memcpy(&h, data.data() + size_t(8 * i + 2 * channel), 2);
            return double(unpackHalf2x16(h).x);
        };
        double before = 0, after = 0, residual = 0, wet = 0;
        for (int i = 0; i < dims.x * dims.y * dims.z; i++) {
            if (at(rhs, i, 2) < .5)
                continue;
            wet++;
            double pre = at(rhs, i, 3), post = at(v, i, 0) + at(v, i, 1) + at(v, i, 2);
            if (i % dims.x)
                post -= at(v, i - 1, 0);
            if ((i / dims.x) % dims.y)
                post -= at(v, i - dims.x, 1);
            if (i >= dims.x * dims.y)
                post -= at(v, i - dims.x * dims.y, 2);
            before += pre * pre;
            after += post * post;
            residual += std::pow(post - pre + at(rhs, i, 0), 2);
        }
        if (wet == 0) {
            verify(false, "pressure grid contains liquid");
            return;
        }
        std::cout << "projection wet " << wet << " RMS " << sqrt(before / wet) << " -> " << sqrt(after / wet)
                  << " residual " << sqrt(residual / wet) << std::endl;
        verify(wet > 0 && std::isfinite(residual), "finite pressure projection");
        if (ctl.scenario == Dam && time + dt > .54f && time + dt < 2.08f)
            verify(residual < before, "multigrid reduces divergence error");
    }
}

void App::surface() {
    auto& d = device;
    if (!cfg.water) {
        mark(Reconstruct);
        mark(Transport);
        mark(Optical);
        return;
    }
    ivec3 screen(blocks(pixels.x, 8), blocks(pixels.y, 8), 1);
    ivec3 points(blocks(cfg.particleCount, 256), 1, 1);
    if (ctl.surface == 0) {
        d.fill(screenBits);
        d.clear(lightFlux);
        d.sync();
        d.run("screenSplat", points);
        d.run("screenX", screen);
        d.run("screenY", screen);
        mark(Reconstruct);
        d.run("screenNormal", screen);
    } else {
        auto g = ivec3(params.grid);
        d.fill(fieldSum);
        d.fill(state, 0, offsetOf(kSurfaceX), 4);
        d.fill(state, 1, offsetOf(kSurfaceY), 8);
        d.fill(state, 0, offsetOf(kLitPhotons), 3 * 4);
        d.fill(state, 0, offsetOf(kVertexCursor), 2 * 4);
        d.fill(state, 0, offsetOf(kVertexCount), 4 * 4);
        d.sync();
        d.fill(state, 1, offsetOf(kInstanceCount), 4);
        d.fill(photons);
        d.sync();
        if (cfg.particleCount >= 4194304) {
            d.fill(acc, 0, 0, size_t(g.x) * g.y * g.z * 4);
            d.sync();
            d.run("sampleMass", points);
        }
        d.run("orient", gridDispatch());
        d.run("ellipsoids", points);
        d.run("initialDistance", g / 4);
        d.run("surfaceList", {blocks(g.x / 4, 8), blocks(g.y / 4, 8), blocks(g.z / 4, 4)});
        for (int i = 0; i < 4; i++)
            d.indirect("smoothDistance", state, offsetOf(kSurfaceX), {{i, 0, 0, 0}, {}});
        mark(Reconstruct);
        if (ctl.surface == 1) {
            d.indirect("march", state, offsetOf(kSurfaceX));
            d.raster(pixels);
        } else
            d.run("sdfView", screen);
        d.run("focus", {64, 64, 1});
        d.run("blurFlux", {64, 64, 1});
    }
    if (ctl.whitewater) {
        d.fill(whiteScreen);
        d.sync();
        d.run("whiteSplat", {blocks(int(params.white.z), 256), 1, 1});
    }
    mark(Transport);
    // Keep fire integration out of the common water-only optical pipeline.
    bool reflectFlames = cfg.gas && ctl.scenario != Boil;
    d.run(reflectFlames ? "refractFire" : "refractScene", screen, {}, true);
    mark(Optical);
}

void App::whitewater() {
    if (!cfg.water || !step || !ctl.whitewater)
        return;
    device.fill(state, 0, offsetOf(kSpray), 4 * 6);
    device.sync();
    device.run("spawnWhite", {blocks(cfg.particleCount, 256), 1, 1});
    device.run("simulateWhite", {blocks(int(params.white.z), 256), 1, 1});
}
} // namespace studio
