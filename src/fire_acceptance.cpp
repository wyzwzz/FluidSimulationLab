#include "lab.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

void Acceptance::scriptFire(int frame, Controls& c) {
    auto& io = ImGui::GetIO();
    io.ConfigInputTrickleEventQueue = false;
    if (recording) {
        if (frame == 230)
            c.setPreset(1);
        if (frame == 390)
            c.setPreset(2);
        if (frame == 545)
            c.p.emit = 0;
        if (frame < 230)
            c.p.yaw += .0034f;
        return;
    }
    if (!fixedStep(frame)) {
        if (frame == 1100)
            c.setPreset(0);
        return;
    }
    if (frame == 0)
        c.burn.pilot = false;
    io.AddKeyEvent(ImGuiKey_I, frame == 45 || frame == 115 || frame == 620);
    io.AddKeyEvent(ImGuiKey_F, frame == 420 || frame == 580);
    io.AddKeyEvent(ImGuiKey_Space, frame == 405 || frame == 417);
    io.AddKeyEvent(ImGuiKey_N, frame == 415);
    if (frame == 406)
        c.burn.bloom = 0;
    if (frame == 407)
        c.burn.bloom = Combustion{}.bloom;
    for (int i = 0; i < 6; i++)
        io.AddKeyEvent(ImGuiKey(ImGuiKey_1 + i), frame == (i ? 407 + i : 413));
    if (frame == 700)
        c.setPreset(1);
    if (frame == 830)
        c.setPreset(2);
    io.AddKeyEvent(ImGuiKey_R, frame == 976);
    if (frame == 976) {
        c.p.emit = 0;
        c.burn.pilot = false;
    }
    if (frame >= 978 && frame <= 990) {
        io.AddMousePosEvent(c.origin.x + c.side * (.46f + .004f * (frame - 978)), c.origin.y + c.side * .64f);
    }
    io.AddMouseButtonEvent(1, frame >= 978 && frame <= 990);
    io.AddKeyEvent(ImGuiKey_F3, frame == 1000 || frame == 1004);
    io.AddKeyEvent(ImGuiKey_F2, frame == 1010 || frame == 1014);
}
fs::path Acceptance::captureFire(int frame) const {
    if (recording)
        return capture3D(frame);
    if ((frame >= 404 && frame <= 413) || frame == 42 || frame == 65 || frame == 465 || frame == 570 ||
        frame == 690 || frame == 810 || frame == 955 || frame == 990 || frame == 1799)
        return folder / ("frame-" + std::to_string(frame) + ".ppm");
    return {};
}
void Acceptance::inspectFire(int frame, Fluid& f) {
    auto verify = [&](bool value, const char* name) {
        std::cout << name << " " << (value ? "PASS" : "FAIL") << std::endl;
        if (!value)
            ++failures;
    };
    if (frame == 1002)
        verify(f.volume && !f.fire, "switch to smoke");
    if (frame == 1012)
        verify(!f.volume, "switch to 2D");
    if (frame == 1016)
        verify(f.fire && switches == 4, "return to fire");
    if (!f.fire)
        return;
    constexpr int n = VolumeN;
    Field active = f.current ? Corrected : Dye;
    auto read = [&](Field which) {
        auto raw = f.gpu.read(f.fields[which].handle, VK_IMAGE_LAYOUT_GENERAL, n, n, 16, n);
        std::vector<float> values(raw.size() / 4);
        std::memcpy(values.data(), raw.data(), raw.size());
        if (!std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v) && v >= 0; })) {
            std::cerr << "negative/nonfinite field " << which << std::endl;
            ++failures;
        }
        return values;
    };
    if (frame == 405 || frame == 406 || frame == 407) {
        auto view = f.gpu.read(f.fields[Output].handle, VK_IMAGE_LAYOUT_GENERAL, N, N, 4);
        if (frame == 405) {
            frozenView = view;
            frozenDensity = f.gpu.read(f.fields[active].handle, VK_IMAGE_LAYOUT_GENERAL, n, n, 16, n);
        } else if (frame == 406) {
            double gain = 0;
            for (size_t i = 0; i < view.size(); i += 4)
                gain += int(frozenView[i]) - view[i];
            std::cout << "mean bloom gain " << gain / (N * N) << std::endl;
            verify(gain > 100000, "HDR bloom");
        } else
            verify(view == frozenView, "restore bloom");
    }
    if (frame == 414 || frame == 415) {
        auto raw = f.gpu.read(f.fields[active].handle, VK_IMAGE_LAYOUT_GENERAL, n, n, 16, n);
        if (frame == 414) {
            verify(visited == 63, "all fire views");
            verify(raw == frozenDensity, "freeze all four channels");
        } else
            verify(raw != frozenDensity, "single reaction step");
    }
    switch (frame) {
    case 42:
    case 65:
    case 114:
    case 404:
    case 420:
    case 465:
    case 570:
    case 615:
    case 690:
    case 810:
    case 955:
    case 976:
    case 990:
    case 1799:
        break;
    default:
        return;
    }
    auto data = read(active);
    double soot = 0, heat = 0, fuel = 0, burn = 0;
    int top = 0;
    for (size_t i = 0; i < data.size(); i += 4) {
        soot += data[i];
        heat += data[i + 1];
        fuel += data[i + 2];
        burn += data[i + 3];
        if (data[i + 3] > .05f)
            top = std::max(top, int((i / 4 / n) % n));
    }
    std::cout << "frame " << frame << " | soot " << soot << " heat " << heat << " fuel " << fuel << " burn/s "
              << burn << " top " << top << std::endl;
    auto thermal = f.gpu.read(f.fields[Hearth].handle, VK_IMAGE_LAYOUT_GENERAL, n, n, 4, n);
    float peak = 0;
    for (size_t j = 0; j < thermal.size(); j += 4) {
        float value;
        std::memcpy(&value, thermal.data() + j, 4);
        if (!(value >= 0 && value <= 1.141f)) {
            verify(false, "hearth bounds");
            break;
        }
        peak = std::max(peak, value);
    }
    std::cout << "hearth peak " << peak << std::endl;
    if (frame == 404)
        verify(peak > .30f, "retained heat");
    if (frame == 570)
        verify(peak < .30f, "cooled burner");
    if (frame == 42 || frame == 976)
        verify(peak == 0, "cold burner");
    if (frame == 42)
        verify(fuel > 100 && heat == 0 && burn == 0 && soot == 0, "cold fuel");
    if (frame == 65)
        verify(soot > 1 && heat > 100 && burn > 100, "ignition");
    if (frame == 114)
        heatBefore = heat;
    if (frame == 404) {
        sustained = burn;
        verify(burn > 100 && heat > .1 * heatBefore && soot > 100 && top > 25, "sustained without pilot");
    }
    if (frame == 420) {
        // After cutoff the other ping-pong image is the transported, pre-reaction state.
        auto before = read(f.current ? Dye : Corrected);
        double error = 0, sootError = 0, spent = 0;
        for (size_t i = 0; i < data.size(); i += 4) {
            double loss = before[i + 2] - data[i + 2];
            spent += loss;
            error += std::abs(loss - data[i + 3] / 60.);
            sootError += std::abs(data[i] - before[i] - .13 * loss);
        }
        std::cout << "spent " << spent << " fuel residual " << error << " soot residual " << sootError
                  << std::endl;
        verify(spent > 1 && error < spent * .0001 && sootError < spent * .0001,
               "per-cell fuel and smoke balance");
        fuelBefore = fuel;
    }
    if (frame == 465)
        verify(fuel < fuelBefore && burn < sustained && soot > 1, "burnout and lingering soot");
    if (frame == 570)
        verify(burn < sustained * .001 && heat < heatBefore * .08, "extinction and cooling");
    if (frame == 615)
        verify(fuel > 100 && burn < sustained * .001, "cold restart without pilot");
    if (frame == 690)
        verify(burn > 100 && soot > 10, "re-ignition");
    if (frame == 810 || frame == 955 || frame == 1799)
        verify(heat > 1 && soot > 1 && burn > 1, "preset combustion");
    if (frame == 976)
        verify(soot + heat + fuel + burn == 0, "reset clears combustion");
    if (frame == 990)
        verify(injection && fuel > 1 && burn > 1, "brush ignites without continuous supply");
}
