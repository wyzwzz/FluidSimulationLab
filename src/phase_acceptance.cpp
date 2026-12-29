#include "lab.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <iostream>

void Acceptance::scriptPhases(int frame, Controls& c) {
    auto& io = ImGui::GetIO();
    io.ConfigInputTrickleEventQueue = false;
    if (recording) {
        if (frame == 250)
            c.setPhases(1);
        if (frame == 465)
            c.setPhases(2);
        if (frame == 310)
            c.phase.hold = false;
        c.p.yaw += .0013f;
        return;
    }
    io.AddKeyEvent(ImGuiKey_Space, frame == 402 || frame == 414 || frame == 950 || frame == 959);
    io.AddKeyEvent(ImGuiKey_N, frame == 413);
    io.AddKeyEvent(ImGuiKey_R, frame == 430);
    io.AddKeyEvent(ImGuiKey_C, frame == 430 || frame == 850);
    io.AddKeyEvent(ImGuiKey_G, frame == 895);
    io.AddKeyEvent(ImGuiKey_F, frame == 1370 || frame == 1510);
    io.AddKeyEvent(ImGuiKey_F5, frame == 1520 || frame == 1524 || frame == 1532);
    io.AddKeyEvent(ImGuiKey_F4, frame == 1528);
    for (int i = 0; i < 6; i++)
        io.AddKeyEvent(ImGuiKey(ImGuiKey_1 + i), frame == (i ? 402 + i : 408) || frame == (i ? 950 + i : 956));
    if (frame == 850)
        c.setPhases(1);
    if (frame == 1085) {
        c.setPhases(2);
        c.phase.drag = 0;
    }
    if (frame == 1220) {
        c.setPhases(2);
        c.phase.drag = Coupling{}.drag;
    }
    if (frame >= 1330 && frame < 1350)
        io.AddMousePosEvent(c.origin.x + c.side * (.39f + .01f * (frame - 1330)), c.origin.y + c.side * .58f);
    io.AddMouseButtonEvent(1, frame >= 1330 && frame < 1350);
    if (frame == 1570)
        c.setPhases(0);
    if (frame == 1571)
        c.phase.hold = false;
}
fs::path Acceptance::capturePhases(int frame) const {
    if (recording)
        return capture3D(frame);
    if (frame == 0 || frame == 92 || frame == 132 || frame == 139 || (frame >= 400 && frame <= 408) ||
        frame == 522 || frame == 830 || frame == 892 || frame == 935 || frame == 956 || frame == 990 ||
        frame == 1040 || (frame >= 950 && frame <= 956) || frame == 1270 || frame == 1310 || frame == 1350 ||
        frame == 1799)
        return folder / ("frame-" + std::to_string(frame) + ".ppm");
    return {};
}
void Acceptance::inspectPhases(int frame, Fluid& f) {
    auto verify = [&](bool pass, const char* name) {
        std::cout << name << " " << (pass ? "PASS" : "FAIL") << std::endl;
        if (!pass)
            ++failures;
    };
    if (frame == 1522)
        verify(!f.coupled && f.volume && !f.water, "F5 smoke");
    if (frame == 1530)
        verify(f.water && !f.coupled, "F4 water");
    if (frame == 1534)
        verify(f.coupled && switches == 4, "return to coupled");
    if (!f.coupled)
        return;
    auto raw = [&](int field) {
        bool grid = field >= Atmosphere;
        return f.gpu.read(f.fields[field].handle, VK_IMAGE_LAYOUT_GENERAL, grid ? GridX : N, grid ? GridY : N,
                          field == Output ? 4 : 16, grid ? GridZ : 1);
    };
    if (frame == 402) {
        frozenDensity = raw(Atmosphere);
        frozenView = raw(Positions);
    }
    if (frame == 412) {
        verify(f.reused, "paused frame reuses output");
        verify(frozenDensity == raw(Atmosphere) && frozenView == raw(Positions), "pause both phases");
        verify(visited == 63, "six coupled views");
    }
    if (frame == 413)
        verify(frozenDensity != raw(Atmosphere) && frozenView != raw(Positions), "single coupled step");
    if (frame == 1350)
        verify(injection, "stir input");
    if (frame == 950)
        frozenView = raw(Output);
    if (frame >= 951 && frame <= 955)
        verify(frozenView != raw(Output), "diagnostic response");
    if (frame == 956)
        verify(frozenView == raw(Output), "restore composite");
    switch (frame) {
    case 0:
    case 92:
    case 139:
    case 400:
    case 430:
    case 522:
    case 830:
    case 892:
    case 935:
    case 956:
    case 990:
    case 1040:
    case 1175:
    case 1309:
    case 1310:
    case 1350:
    case 1399:
    case 1509:
    case 1799:
        break;
    default:
        return;
    }
    auto floats = [&](int field) {
        auto bytes = raw(field);
        std::vector<float> values(bytes.size() / 4);
        std::memcpy(values.data(), bytes.data(), bytes.size());
        if (!std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); }))
            verify(false, "finite fields");
        return values;
    };
    auto gas = floats(Atmosphere), air = floats(Air), reaction = floats(Transfer), exchange = floats(Exchange);
    auto pos = floats(Positions), vel = floats(Speeds);
    double liquidTotal = 0, steam = 0, heat = 0, burn = 0, evap = 0, impulse = 0, energy = 0, flow = 0,
           high = 0;
    size_t invalid = 0;
    for (size_t i = 0; i < pos.size(); i += 4) {
        float m = pos[i + 3];
        liquidTotal += m;
        invalid += m < 0 || m > 1 ||
                   (m > 0 && (pos[i] < .19 || pos[i] > GridX - .19 || pos[i + 1] < .19 ||
                              pos[i + 1] > GridY - .19 || pos[i + 2] < .19 || pos[i + 2] > GridZ - .19));
        for (int j = 0; j < 3; j++)
            energy += m * vel[i + j] * vel[i + j];
    }
    for (size_t i = 0; i < gas.size(); i += 4) {
        steam += gas[i + 3];
        if ((i / 4 / GridX) % GridY > 35)
            high += gas[i + 3];
        heat += gas[i + 1];
        burn += reaction[i + 1];
        evap += reaction[i];
        invalid +=
            reaction[i] < 0 || reaction[i] > reaction[i + 3] + .0001f || reaction[i + 2] != 2 * reaction[i];
        for (int j = 0; j < 4; j++)
            invalid += gas[i + j] < 0;
        for (int j = 0; j < 3; j++) {
            impulse += std::abs(exchange[i + j]);
            flow += air[i + j] * air[i + j];
        }
    }
    std::cout << std::setprecision(10) << "frame " << frame << " water " << liquidTotal << " vapour " << steam
              << " upper " << high << " evaporated " << evap << " heat " << heat << " burn " << burn
              << " impulse " << impulse << " liquid v2 " << energy / liquidTotal << " gas v2 "
              << flow / (gas.size() / 4) << std::endl;
    verify(invalid == 0 && liquidTotal > 200000, "mass, nonnegative fields and bounds");
    if (frame == 0 || frame == 430)
        verify(liquidTotal == N * N && steam == 0 && heat == 0 && energy == 0, "clean reset");
    if (frame == 92 || frame == 522)
        verify(burn > 100 && steam < 1 && heat > 1000, "dry burner");
    if (frame == 400) {
        quenched = burn;
        verify(steam > 5 && liquidTotal < N * N - 5 && high > 1, "steam forms and rises after release");
    }
    if (frame == 830) {
        verify(steam == 0 && liquidTotal == N * N && impulse == 0, "uncoupled control");
        verify(burn > 100 && quenched < burn * .15, "water suppresses combustion");
    }
    if (frame == 990)
        verify(steam > 1 && liquidTotal < 262144 && impulse > 0, "falling water and steam");
    if (frame == 1175) {
        noDragEnergy = energy;
        noDragAir = flow;
        verify(impulse == 0 && evap > 0, "thermal exchange without drag");
    }
    if (frame == 1309) {
        waterBefore = liquidTotal;
        steamBefore = steam;
    }
    if (frame == 1310) {
        sustained = evap;
        double liquidLoss = waterBefore - liquidTotal;
        auto drift = floats(Drift);
        auto divRms = [](const std::vector<float>& faces) {
            double sum = 0;
            for (int i = 0; i < int(GridX * GridY * GridZ); i++) {
                double d = faces[4 * i] + faces[4 * i + 1] + faces[4 * i + 2];
                if (i % GridX)
                    d -= faces[4 * (i - 1)];
                if ((i / GridX) % GridY)
                    d -= faces[4 * (i - GridX) + 1];
                if (i >= int(GridX * GridY))
                    d -= faces[4 * (i - GridX * GridY) + 2];
                sum += d * d;
            }
            return std::sqrt(sum / (GridX * GridY * GridZ));
        };
        double before = divRms(drift), after = divRms(air);
        std::cout << "gas divergence RMS " << before << " -> " << after << std::endl;
        verify(before > 0 && after < before, "gas projection");
        double vented = 0;
        for (size_t i = 3; i < drift.size(); i += 4)
            vented += drift[i];
        double gained = steam + vented - steamBefore * std::exp(-.62 / 60.);
        std::cout << "one-step liquid loss " << liquidLoss << " vapour gained " << gained << " source " << evap
                  << std::endl;
        verify(evap > .05 && std::abs(liquidLoss - evap) < .001 * evap && std::abs(gained - evap) < .001 * evap,
               "phase mass budget");
        verify(impulse > 1 && energy > noDragEnergy * 1.05 && std::abs(flow - noDragAir) > noDragAir * .01,
               "two-way drag");
    }
    if (frame == 1399) {
        verify(evap < .1 * sustained && heat < 1400, "cooling after cutoff");
        heatBefore = heat;
    }
    if (frame == 1799)
        verify(energy > 0 && impulse > 0 && steam > 0, "variable step release and exchange");
    if (frame == 1509)
        verify(evap < .1 && heat < heatBefore * .15, "heat cutoff");
}
