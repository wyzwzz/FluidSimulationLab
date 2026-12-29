#include "app.hpp"
#include <cstring>
#include <cmath>
#include <algorithm>
namespace studio {
void App::phaseConstants() {
    auto& u = params;
    if (ctl.coupling)
        u.features.x |= 16;
    if (ctl.pilot)
        u.features.x |= 64;
    if (ctl.heater)
        u.features.x |= 128;
    u.climate = {ctl.heatTransfer, ctl.condense, ctl.power, ctl.latent};
    u.wood = {ctl.dragRate, ctl.dryTime, ctl.pilotPower, 0};
    if (ctl.scenario == Quench && time < ctl.hoseDelay)
        u.flags.y = 0;
}
void App::phasePanel() {
    if (!cfg.gas)
        return;
    if (cfg.water && ImGui::CollapsingHeader("相变与换热", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("耦合 C", &ctl.coupling);
        ImGui::SameLine(145);
        if (ctl.scenario == Boil)
            ImGui::Checkbox("加热 H", &ctl.heater);
        else {
            ImGui::Checkbox("引火 I", &ctl.pilot);
            ImGui::Checkbox("氧气 O", &ctl.oxygen);
        }
        if (ctl.scenario == Quench) {
            slider("放水延时", &ctl.hoseDelay, 0, 5);
            slider("干燥时间", &ctl.dryTime, .5f, 12);
            slider("引火加热", &ctl.pilotPower, 0, 3);
        }
        slider("热交换", &ctl.heatTransfer, 0, 50);
        if (ctl.scenario != OilFire) {
            slider("凝结率", &ctl.condense, 0, 12);
            slider("潜热", &ctl.latent, 1, 10);
        }
        if (ctl.scenario == Boil)
            slider("加热功率", &ctl.power, 0, 22);
        slider("拖曳", &ctl.dragRate, 0, 48);
        ImGui::Text("蒸发 %.2f    冷凝 %.2f", stats()[kEvaporation] / 4096., stats()[kCondensed] / 65536.);
        ImGui::Text("滴落 %.3f    油气 %.2f", stats()[kDrips] / 4096., stats()[kOilReleased] / 4096.);
        ImGui::Text("外部加热 %.1f    潜热 %.1f", stats()[kHeater] / 4096.,
                    stats()[kEvaporation] * ctl.latent / 4096.);
        ImGui::Text("入口 %.0f    出口 %.0f", stats()[kInflow] / 128., stats()[kOutflow] / 128.);
    } else if (!cfg.water && ctl.scenario != Smoke && ctl.scenario != Wake)
        ImGui::Checkbox("持续引火  I", &ctl.pilot);
}
void App::exchangeHeat() {
    auto& d = device;
    if (!cfg.gas) {
        auto dimensions = gridDispatch();
        if (!world.colliders && ctl.scenario != Tap)
            dimensions.y = 1;
        d.run("wetWall", dimensions, {{}, {dt, time, 0, 0}});
        return;
    }
    if (cfg.water)
        d.fill(phasePages);
    d.fill(state, 0, offsetOf(kDripCursor), 4);
    d.fill(state, 0, offsetOf(kEvaporation), 16 * 4);
    d.sync();
    Push args{{}, {dt, time, 0, 0}};
    d.run("matchPhase", gridDispatch(), args);
    d.run("commitHeat", gridDispatch(), args);
}
void App::inspectPhase() {
    size_t n = size_t(params.grid.x) * params.grid.y * params.grid.z;
    auto raw = device.read(account, n * 48);
    double before = 0, after = 0, vapor = 0, other = 0, total = 0, sensible = 0, latentHeat = 0, received = 0;
    double massError = 0, heatError = 0, filmMass = 0, held = 0, source = 0, transferred = 0;
    for (size_t i = 0; i < n; i++) {
        vec4 a[3];
        std::memcpy(a, raw.data() + i * 48, 48);
        filmMass += a[2].x;
        held += a[2].y;
        source += a[2].z;
        transferred += a[2].w;
        before += a[0].x;
        after += a[0].y;
        vapor += a[0].z;
        other += a[0].w;
        total += a[1].x;
        sensible += a[1].y;
        latentHeat += a[1].z;
        received += a[1].w;
        massError += std::abs(double(a[0].x) - a[0].y - a[0].z - a[0].w);
        heatError += std::abs(double(a[1].x) - a[1].y - a[1].z);
    }
    double wet = stats()[kMoisture] / 4096., charred = stats()[kCharring] / 4096.;
    peakCondensed = std::max(peakCondensed, received);
    peakWet = std::max(peakWet, wet);
    peakDrip = std::max(peakDrip, stats()[kDrips] / 4096.);
    peakChar = std::max(peakChar, charred);
    std::cout << "exchange " << frame << " mass " << before << " -> " << after << " evaporated " << vapor
              << " oil/drop " << other << " condensed " << received << " drip " << stats()[kDrips] / 4096.
              << " balance " << massError << std::endl;
    std::cout << "energy " << total << " sensible " << sensible << " latent " << latentHeat << " residual "
              << heatError << " wet " << wet << " char " << charred << " boiling " << stats()[kBoiling]
              << " liquid fuel " << stats()[kOilReleased] / 4096. << std::endl;
    verify(massError < .06 + 1e-6 * before && heatError < .15 + 1e-5 * std::abs(total),
           "interface mass and enthalpy");
    double inlet = stats()[kInflow] / 128., outlet = stats()[kOutflow] / 128.;
    double pending = stats()[kCondensed] / 65536.;
    double inventory =
        lastMass + filmMass + held + lastSteam + pending + (ctl.scenario == OilFire ? lastGasFuel : 0.);
    if (frame == 0)
        initialInventory = inventory;
    double drift = inventory - initialInventory - inlet + outlet;
    // The domain is open. The inventory residual includes boundary losses,
    // combustion and interpolation error, unlike the local exchange residual.
    double trackedHeat = lastHeat + 1.2 * lastGasHeat + (lastSteam + held) * ctl.latent;
    std::cout << "inventory " << frame << " liquid " << lastMass << " film " << filmMass << " bubbles " << held
              << " airborne " << lastSteam << " pending " << pending << " inflow " << inlet << " outflow "
              << outlet << " open delta " << drift << " stored heat " << trackedHeat << " heater " << source
              << " gas/solid heat " << transferred << std::endl;
    verify(std::isfinite(drift + trackedHeat) && filmMass >= 0 && held >= 0, "finite open-system inventory");
    if (ctl.scenario == Boil && initialInventory > 0. && frame <= 540)
        verify(std::abs(drift) < .16 * initialInventory, "short-run boiler inventory drift below 16 percent");
    if (opts.suite == "control") {
        if (frame == 93)
            initialBurn = lastBurn;
        if (frame == 220)
            verify(lastBurn > initialBurn * .6 && initialBurn > 1 && wet == 0 && peakSteam == 0,
                   "uncoupled control stays lit");
        return;
    }
    if (opts.suite != "phase")
        return;
    if (ctl.scenario == Boil && frame == 325) {
        verify(peakSteam > 1 && peakCondensed > 0 && peakDrip > 0, "evaporation and condenser return");
    }
    if (ctl.scenario == OilFire && frame == 178) {
        verify(peakBurn > 0 && stats()[kOilReleased] > 0, "liquid fuel produces flame");
    }
    if (ctl.scenario == Quench) {
        if (frame == 93) {
            initialBurn = lastBurn;
            verify(initialBurn > 0 && charred > 0, "dry wood ignition and char");
        }
        if (frame == 220) {
            quenchedBurn = lastBurn;
            verify(peakWet > 0 && peakSteam > 0 && lastBurn < initialBurn * .19,
                   "wet wood and fire suppression");
        }
        if (frame == 540)
            verify(lastBurn > initialBurn * .1 && lastBurn > quenchedBurn * 1.25 && wet < peakWet * .85,
                   "drying and reignition");
        if (frame == 780)
            verify(lastBurn > initialBurn * .10 && wet < peakWet * .70, "sustained burn after drying");
    }
}
} // namespace studio
