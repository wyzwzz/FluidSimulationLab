#include "lab.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <numeric>

void Acceptance::script3D(int frame, Controls& c) {
    auto& io = ImGui::GetIO();
    io.ConfigInputTrickleEventQueue = false;
    auto move = [&](float u, float v) {
        io.AddMousePosEvent(c.origin.x + c.side * u, c.origin.y + c.side * v);
    };
    if (recording) {
        c.orbit = true;
        if (frame == 344)
            c.p.obstacle = 1;
        if (frame >= 396 && frame < 455) {
            float t = (frame - 396) / 59.f;
            move(.23f + .52f * t, .61f - .27f * std::sin(3.14f * t));
        } else
            io.AddMousePosEvent(-1, -1);
        io.AddMouseButtonEvent(1, frame >= 396 && frame < 455);
        return;
    }
    if (!fixedStep(frame)) {
        // Repeat from rest at the actual interactive frame interval.
        if (frame == 700) {
            c = Controls(true);
            io.AddMouseButtonEvent(1, false);
            io.AddMousePosEvent(-1, -1);
        }
        return;
    }
    // Freeze the same density field for all lighting and camera comparisons.
    io.AddKeyEvent(ImGuiKey_Space, frame == 410 || frame == 441);
    if (frame == 411)
        c.p.shadow = 0;
    if (frame == 412) {
        c.p.shadow = 1;
        c.p.lightAngle = 1.8f;
    }
    if (frame == 413)
        c.p.lightAngle = Params{}.lightAngle;
    if (frame >= 414 && frame <= 426)
        move(.65f - .025f * (frame - 414), .46f + .009f * (frame - 414));
    io.AddMouseButtonEvent(0, frame >= 414 && frame <= 426);
    if (frame == 428)
        io.AddMouseWheelEvent(0, 2);
    for (int i = 0; i < 5; i++)
        io.AddKeyEvent(ImGuiKey(ImGuiKey_1 + i), frame == (i ? 429 + i : 435));
    io.AddKeyEvent(ImGuiKey_N, frame == 439);
    if (frame == 441) {
        c.p.obstacle = 1;
        c.p.emit = 0;
    }
    if (frame >= 442 && frame < 471)
        move(.29f + .012f * (frame - 442), .72f - .008f * (frame - 442));
    io.AddMouseButtonEvent(1, frame >= 442 && frame < 471);
    if (frame == 472) {
        c.p.emit = 1;
        io.AddMousePosEvent(-1, -1);
    }
    io.AddKeyEvent(ImGuiKey_F2, frame == 500 || frame == 505);
    io.AddKeyEvent(ImGuiKey_R, frame == 698);
    if (frame == 699) {
        c.p.emit = 0;
        move(.38f, .35f);
        io.AddMouseButtonEvent(1, true);
    }
}
fs::path Acceptance::capture3D(int frame) const {
    if (recording) {
        if (frame % 2)
            return {};
        return folder / ("take-" + std::to_string(frame / 2) + ".ppm");
    }
    if (frame == 110 || frame == 85 || frame == 137 || frame == 409 || (frame >= 410 && frame <= 413) ||
        frame == 427 || frame == 429 || (frame >= 430 && frame <= 433) || frame == 472 || frame == 504 ||
        frame == 697 || frame == 698 || frame == 1799)
        return folder / ("frame-" + std::to_string(frame) + ".ppm");
    return {};
}
void Acceptance::inspect3D(int frame, Fluid& f) {
    constexpr int n = VolumeN;
    auto checkTest = [&](bool result, const char* label) {
        std::cout << label << " " << (result ? "PASS" : "FAIL") << std::endl;
        if (!result)
            ++failures;
    };
    if (frame == 504)
        checkTest(!f.volume, "switch to 2D");
    if (frame == 506)
        checkTest(f.volume && switches == 2, "return to 3D");
    if (!f.volume)
        return;
    auto raw = [&](Field which, int channels) {
        return f.gpu.read(f.fields[which].handle, VK_IMAGE_LAYOUT_GENERAL, n, n, channels * 4, n);
    };
    auto floats = [&](Field which, int channels) {
        auto bytes = raw(which, channels);
        std::vector<float> data(bytes.size() / 4);
        std::memcpy(data.data(), bytes.data(), bytes.size());
        if (!std::all_of(data.begin(), data.end(), [](float v) { return std::isfinite(v); })) {
            std::cerr << "nonfinite field " << which << std::endl;
            ++failures;
        }
        return data;
    };
    Field active = f.current ? Corrected : Dye;
    if (frame == 410 || frame == 411) {
        auto light = floats(Predictor, 2);
        double lost = 0;
        for (size_t j = 0; j < light.size(); j += 2)
            lost += std::abs(1. - light[j]);
        checkTest(frame == 410 ? lost > 1000 : lost == 0, "light transmittance volume");
    }
    if (frame == 410 || frame == 411 || frame == 412 || frame == 413 || frame == 427 || frame == 429) {
        auto view = f.gpu.read(f.fields[Output].handle, VK_IMAGE_LAYOUT_GENERAL, N, N, 4);
        if (frame == 410) {
            frozenView = view;
            frozenDensity = raw(active, 2);
        } else {
            long long delta = 0, gain = 0;
            for (size_t i = 0; i < view.size(); i += 4) {
                int change = int(view[i]) - frozenView[i];
                delta += std::abs(change);
                gain += change;
            }
            std::cout << "frame " << frame << " | mean abs red change " << double(delta) / (N * N)
                      << " | signed " << double(gain) / (N * N) << std::endl;
            if (frame == 411)
                checkTest(gain > 100000, "disable self-shadow brightens image");
            if (frame == 412)
                checkTest(delta > 150000, "light azimuth");
            if (frame == 413)
                checkTest(view == frozenView, "restore light");
            if (frame == 427) {
                checkTest(delta > 300000, "orbit");
                frozenView = view;
            }
            if (frame == 429)
                checkTest(delta > 300000, "zoom");
        }
    }
    if (frame == 438) {
        checkTest(visited == 31, "all 3D views");
        checkTest(frozenDensity == raw(active, 2), "pause preserves volume");
    }
    if (frame == 439)
        checkTest(frozenDensity != raw(active, 2), "single step");
    if (frame == 471)
        checkTest(injection, "right mouse injection");
    if (frame == 698) {
        auto data = raw(active, 2);
        checkTest(std::all_of(data.begin(), data.end(), [](auto v) { return v == 0; }),
                  "clear 3D density and heat");
    }
    if (frame == 699) {
        auto data = floats(active, 2);
        double mass = 0;
        for (size_t i = 0; i < data.size(); i += 2)
            mass += data[i];
        checkTest(mass > 1, "isolated right mouse smoke with emitter off");
    }
    if (frame != 110 && frame != 410 && frame != 697 && frame != 1799)
        return;
    auto vel = floats(Velocity, 4), div = floats(Divergence, 1), dye = floats(active, 2);
    floats(Pressure, 1);
    floats(Vorticity, 4);
    floats(Predictor, 2);
    double mass = 0, above = 0, pre = 0, post = 0, depthEnergy = 0, leak = 0, wall = 0;
    int slices = 0;
    auto solid = [&](int x, int y, int z) {
        float a = (x + .5f) / n - .5f, b = (y + .5f) / n - .435f, c = (z + .5f) / n - .5f;
        return frame == 697 && a * a + b * b + c * c < .10f * .10f;
    };
    for (int z = 0; z < n; z++) {
        double slice = 0;
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                int i = x + n * (y + n * z);
                float u = vel[4 * i], v = vel[4 * i + 1], w = vel[4 * i + 2];
                double d = u + v + w;
                if (x)
                    d -= vel[4 * (i - 1)];
                if (y)
                    d -= vel[4 * (i - n) + 1];
                if (z)
                    d -= vel[4 * (i - n * n) + 2];
                if (x == n - 1 || solid(x, y, z) || solid(x + 1, y, z))
                    wall += std::abs(u);
                if (y == n - 1 || solid(x, y, z) || solid(x, y + 1, z))
                    wall += std::abs(v);
                if (z == n - 1 || solid(x, y, z) || solid(x, y, z + 1))
                    wall += std::abs(w);
                if (solid(x, y, z))
                    leak += std::abs(dye[2 * i]);
                pre += div[i] * div[i];
                post += d * d;
                depthEnergy += w * w;
                mass += dye[2 * i];
                slice += dye[2 * i];
                if (y > n / 2)
                    above += dye[2 * i];
            }
        if (slice > 1)
            ++slices;
    }
    std::cout << "frame " << frame << " | div RMS " << sqrt(pre / (n * n * n)) << " -> "
              << sqrt(post / (n * n * n)) << " | density " << mass << " upper " << above << " slices " << slices
              << " z energy " << depthEnergy << " | wall " << wall << " leak " << leak << std::endl;
    checkTest(mass > 100 && slices > 16 && depthEnergy > 1, "3D transport");
    checkTest(pre > 0 && post < pre, "3D pressure projection");
    checkTest(wall < .0001 && leak < .0001, "no through-flow or solid smoke");
    if (frame == 410 || frame == 697)
        checkTest(above > 100, "plume reaches upper half");
}
