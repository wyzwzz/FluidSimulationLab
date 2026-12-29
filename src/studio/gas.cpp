#include "app.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
namespace studio {
void App::gasConstants() {
    auto& u = params;
    int previous = ctl.reset ? cfg.gasSize : u.smoke.x;
    int n = previous;
    if (ctl.reset)
        lastGridChange = frame;
    if (step && cfg.gas) {
        const int levels[] = {128, 192, 256, 384};
        int level = int(std::find(std::begin(levels), std::end(levels), previous) - levels);
        int side = atlasSide(cfg.gasSize);
        float occupancy = float(stats()[kBricksX]) / (side * side * side);
        float budget = cfg.gridScale == 2 ? 33.33f : 16.67f;
        float simulation = times[GasStep] + times[Lighting];
        bool overloaded = simulation > budget * (cfg.water ? .32f : .58f) || avgTotal > budget * 1.05f;
        if (!ctl.dynamic)
            n = cfg.gasSize;
        else if (level > 0 && (occupancy > .72f || (frame - lastGridChange > 32 && overloaded)))
            n = levels[level - 1];
        else if (n < cfg.gasSize && level < 3 && occupancy < .12f && frame - lastGridChange > 165 &&
                 avgTotal < budget * .58f && simulation < budget * .14f)
            n = levels[level + 1];
        if (opts.suite == "regrid")
            n = frame < 90 ? 256 : frame < 141 ? 128 : 192;
        if (n != previous) {
            lastGridChange = frame;
            std::cout << "gas resolution " << previous << " -> " << n << " frame " << frame << std::endl;
        }
    }
    u.features.y = previous;
    float speed = ctl.reset ? 0 : std::bit_cast<float>(stats()[kGasSpeedBits]);
    // A trace integrates at most six RK2 segments of 2.8 cells.
    float distanceLimit = std::min(16.f, ctl.gasCfl * (ctl.multiRate ? 2.5f : 1.f));
    ctl.gasSteps =
        std::clamp(int(std::ceil(std::clamp(speed, 0.f, 130.f) * dt * n / (96.f * distanceLimit))), 1, 6);
    if (ctl.multiRate)
        ctl.gasSteps = std::max(ctl.gasSteps, int(std::ceil(30.f * dt - .0001f)));
    u.smoke = {n, n / 8, atlasSide(cfg.gasSize), ctl.gasSteps};
    int scale = ctl.volumeScale;
    u.volumeView = {blocks(pixels.x, scale), blocks(pixels.y, scale), scale, int(ctl.multiRate)};
    u.flags.w = (ctl.fuel ? 1 : 0) | (ctl.oxygen ? 2 : 0) | (ctl.open ? 4 : 0) | (ctl.embers ? 8 : 0) |
                (ctl.multiscatter ? 16 : 0) | (ctl.noise ? 32 : 0);
    u.fire = {ctl.feed, ctl.burnRate, ctl.oxygenFeed, ctl.smokeYield};
    u.volume = {ctl.extinction, ctl.anisotropy, ctl.emissionGain, ctl.turbulent};
    u.wind = {ctl.wind, ctl.settling, ctl.thermalDiff, ctl.lift};
    u.phase.x = ctl.vort;
}
void App::gasPanel() {
    if (!cfg.gas)
        return;
    bool smoke = ctl.scenario == Smoke || ctl.scenario == Wake;
    bool vapor = ctl.scenario == Boil;
    if (ImGui::CollapsingHeader(smoke || vapor ? "气体输运" : "燃烧与气体",
                                cfg.water ? 0 : ImGuiTreeNodeFlags_DefaultOpen)) {
        const char* names[] = {"128 x 128 x 128", "192 x 192 x 192", "256 x 256 x 256", "384 x 384 x 384"};
        const int values[] = {128, 192, 256, 384};
        int index = 0;
        while (index < 3 && ctl.resolution != values[index])
            index++;
        if (ImGui::Combo("稀疏网格", &index, names, 4)) {
            ctl.resolution = values[index];
            ctl.volumeScale = values[index] == 384 ? 3 : 2;
            if (ctl.multiRate)
                ctl.gasCfl = values[index] == 384 ? 6.65f : 5.85f;
            ctl.rebuild = true;
        }
        if (!vapor) {
            ImGui::Checkbox(smoke ? "烟源" : "燃料", &ctl.fuel);
            ImGui::SameLine(135);
        }
        ImGui::Checkbox("开放边界", &ctl.open);
        if (!vapor)
            slider("供给", &ctl.feed, 0, 2);
        if (!smoke && !vapor) {
            ImGui::Checkbox("氧气", &ctl.oxygen);
            ImGui::SameLine(135);
            ImGui::Checkbox("火星", &ctl.embers);
            slider("含氧量", &ctl.oxygenFeed, .05f, 1.5f);
            slider("反应速率", &ctl.burnRate, .3f, 9.f);
            slider("产烟量", &ctl.smokeYield, .005f, .6f);
            slider("辐射强度", &ctl.emissionGain, .1f, 3.f);
        }
        slider("横风", &ctl.wind, -30, 30);
        slider("浮力", &ctl.lift, 0, 2.5);
        if (!cfg.water)
            ImGui::Checkbox("轨迹子步", &ctl.multiRate);
        slider("气体 CFL", &ctl.gasCfl, 1.25f, 7.f);
        slider("热扩散", &ctl.thermalDiff, 0, 4);
        slider("沉降", &ctl.settling, 0, 6);
        slider("涡量增强", &ctl.vort, 0, 30);
        ImGui::Checkbox("小波湍流", &ctl.noise);
        slider("小尺度扰动", &ctl.turbulent, 0, 18);
        ImGui::Text("%d³    %u 活跃块    %d 子步", params.smoke.x, stats()[kBricksX], ctl.gasSteps);
    }
    if (ImGui::CollapsingHeader("体积光照")) {
        slider("采样间距", &ctl.volumeScale, 1, 3);
        ImGui::Checkbox("多重散射", &ctl.multiscatter);
        slider("消光", &ctl.extinction, .05f, 3.f);
        slider("各向异性", &ctl.anisotropy, -.7f, .88f);
    }
}
void App::gasStep() {
    if (!cfg.gas || (!step && !ctl.reset))
        return;
    auto& d = device;
    int n = params.smoke.y;
    ivec3 pageGroups{blocks(n * n * n, 128), 1, 1};
    if (ctl.reset) {
        d.fill(pages);
        d.fill(embers);
        d.sync();
        d.run("noiseTile", {8, 8, 16});
    }
    d.fill(state, 0, offsetOf(kDropped), 3 * 4);
    d.sync();
    for (int s = 0; s < ctl.gasSteps; s++) {
        Push args{{0, s, 0, 0}, {dt / ctl.gasSteps, time + dt * (s + 1) / ctl.gasSteps, 0, 0}};
        d.fill(state, 0, offsetOf(kBricksX), 4);
        d.fill(state, 1, offsetOf(kBricksY), 8);
        d.sync();
        int span = s == 0 ? std::max(n, params.features.y / 8) : n;
        d.run("shiftPages", {blocks(span * span * span, 128), 1, 1}, args);
        d.run("activate", pageGroups, args);
        d.run("packPages", pageGroups, args);
        d.run("waveLimit", {1, 1, 1}, args);
        for (auto name : {"advection", "padPredict", "curlGas", "correctGas", "velocityRHS"})
            d.indirect(name, state, offsetOf(kBricksX), args);
        for (int j = 0; j < 4; j++) {
            args.work.x = j & 1;
            d.indirect("pressureTile", state, offsetOf(kBricksX), args);
        }
        d.indirect("projectGas", state, offsetOf(kBricksX), args);
        d.indirect("padGas", state, offsetOf(kBricksX), args);
    }
    if (ctl.embers && step) {
        d.fill(state, 0, offsetOf(kSparks), 4);
        d.sync();
        Push args{{}, {dt, time, 0, 0}};
        d.indirect("emitSparks", state, offsetOf(kBricksX), args);
        d.run("moveSparks", {256, 1, 1}, args);
    }
}
void App::gasLight() {
    if (!cfg.gas)
        return;
    auto& d = device;
    if (automated && !opts.recording && capture)
        d.indirect("reportGas", state, offsetOf(kBricksX));
    d.indirect("illuminate", state, offsetOf(kBricksX));
    d.indirect("padLight", state, offsetOf(kBricksX));
    if (ctl.multiscatter) {
        d.indirect("scatterLight", state, offsetOf(kBricksX));
        d.indirect("padBounce", state, offsetOf(kBricksX));
    }
}
void App::gasRender() {
    if (!cfg.gas)
        return;
    auto& d = device;
    if (ctl.embers) {
        d.fill(sparks);
        d.sync();
        d.run("drawSparks", {256, 1, 1});
    }
    d.run("renderGas", {blocks(params.volumeView.x, 8), blocks(params.volumeView.y, 8), 1});
    d.run("compositeGas", {blocks(pixels.x, 8), blocks(pixels.y, 8), 1});
}
void App::inspectGas() {
    uint count = stats()[kBricksX];
    int side = atlasSide(cfg.gasSize);
    std::cout << "gas n " << params.smoke.x << " active " << count << " dropped " << stats()[kDropped]
              << " speed " << std::bit_cast<float>(stats()[kGasSpeedBits]) << " sparks " << stats()[kSparks]
              << std::endl;
    verify(count <= uint(side * side * side) && stats()[kDropped] == 0, "sparse brick capacity");
    dvec4 gas(0), activity(0), distribution(0);
    if (count > 0) {
        auto data = device.read(reports, size_t(count) * 48);
        for (uint i = 0; i < count; i++) {
            vec4 pair[3];
            std::memcpy(pair, data.data() + i * 48, 48);
            gas += dvec4(pair[0]);
            activity += dvec4(pair[1]);
            distribution += dvec4(pair[2]);
        }
    }
    double cell = std::pow(96. / params.smoke.x, 3);
    gas *= cell;
    activity *= cell;
    distribution *= cell;
    lastBurn = activity.x;
    lastSteam = gas.w;
    lastGasHeat = gas.y;
    lastGasFuel = gas.z;
    peakBurn = std::max(peakBurn, lastBurn);
    peakSteam = std::max(peakSteam, gas.w);
    std::cout << "gas " << frame << " soot " << gas.x << " heat " << gas.y << " fuel " << gas.z << " steam "
              << gas.w << " burn " << lastBurn << " oxygen used " << activity.y << " mean Y "
              << activity.z / std::max(1.e-9, gas.x) << " condensed mist " << activity.w << std::endl;
    verify(std::isfinite(gas.x + gas.y + gas.z + gas.w + lastBurn) && stats()[kInvalid] == 0,
           "finite gas and bounded oxygen");
    if (opts.suite == "regrid") {
        if (frame == 90 || frame == 141) {
            verify(params.smoke.x == (frame == 90 ? 128 : 192), "gas grid changed");
            verify(lastTracer > 1 && gas.x > lastTracer * .7 && gas.x < lastTracer * 1.3,
                   "smoke survives resampling");
        }
        lastTracer = gas.x;
    }
    if (ctl.scenario == Wake || ctl.scenario == Room) {
        std::cout << "tracer centroid X " << distribution.x / std::max(1.e-9, gas.x) << " downstream "
                  << distribution.y << " elevated " << distribution.z << " inside solid " << distribution.w
                  << std::endl;
        verify(distribution.w == 0, "impermeable gas obstacle");
        if (frame >= 179 && ctl.scenario == Wake)
            verify(distribution.y > 1, "smoke reaches the lee side");
        if (frame >= 179 && ctl.scenario == Room)
            verify(distribution.z > 1, "smoke accumulates near ceiling");
    }
    if (frame >= 90 && ctl.fuel && (ctl.scenario == Smoke || ctl.scenario == Wake))
        verify(gas.x > 1. && (ctl.scenario == Wake || activity.z / gas.x > 6.), "transport of injected smoke");
    if (frame >= 90 && ctl.scenario >= Camp && ctl.scenario <= Room && ctl.fuel && ctl.oxygen)
        verify(lastBurn > 0 && activity.y > 0, "fire consumes fuel and oxygen");
    if (opts.suite == "oxygen") {
        if (frame == 100) {
            initialBurn = lastBurn;
            verify(initialBurn > 1 && activity.y > 0, "ignition consumes oxygen");
        }
        if (frame == 126)
            verify(lastBurn < .001, "oxygen cutoff extinguishes reaction");
        if (frame == 178)
            verify(lastBurn > initialBurn * .1, "reaction returns after oxygen restoration");
    }
}
} // namespace studio
