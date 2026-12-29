#include "lab.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <numeric>

void Acceptance::script(int frame, Controls& c, Gpu& gpu) {
    auto& io = ImGui::GetIO();
    io.ConfigInputTrickleEventQueue = false;
    auto move = [&](float u, float v) {
        io.AddMousePosEvent(c.origin.x + c.side * u, c.origin.y + c.side * v);
    };
    if (recording) {
        // Ten simulated seconds. Move the disk, then paint a curved stroke.
        if (frame >= 540 && frame < 720) {
            float t = (frame - 540) / 180.f;
            move(.5f + .21f * std::sin(5 * t), .51f - .19f * std::sin(3.14f * t));
        } else if (frame >= 780 && frame < 960) {
            float t = (frame - 780) / 180.f;
            move(.15f + .70f * t, .35f + .167f * std::sin(6 * t));
        } else
            io.AddMousePosEvent(-1, -1);
        io.AddMouseButtonEvent(0, (frame >= 540 && frame < 720) || (frame >= 780 && frame < 960));
        return;
    }
    if (frame == 0)
        c.p.emit = 0;
    if (frame >= 1 && frame <= 20)
        move(.14f + .009f * frame, .68f);
    if (frame == 1 || frame == 421)
        io.AddMouseButtonEvent(0, true);
    if (frame == 21 || frame == 446)
        io.AddMouseButtonEvent(0, false);
    io.AddKeyEvent(ImGuiKey_Space, frame == 21 || frame == 23);
    io.AddKeyEvent(ImGuiKey_N, frame == 22);
    io.AddKeyEvent(ImGuiKey_R, frame == 23);
    if (frame == 23) {
        c.p.emit = 1;
        io.AddMousePosEvent(-1, -1);
    }
    for (int i = 0; i < 7; i++)
        io.AddKeyEvent(ImGuiKey(ImGuiKey_1 + i), frame == (i ? 412 + i : 419));
    if (frame >= 421 && frame <= 445)
        move(.5f + (frame - 421) * .008f, .51f);
    if (frame >= 448 && frame <= 463)
        move(.3f, .8f - (frame - 448) * .009f);
    if (frame == 448)
        io.AddMouseButtonEvent(1, true);
    if (frame == 464)
        io.AddMouseButtonEvent(1, false);
    if (frame == 464)
        glfwSetWindowSize(gpu.window, 1120, 780);
}
void Acceptance::observe(const Controls& c) {
    if (volume && !c.volume)
        return;
    injection |= c.p.stroke != 0;
    centerX = c.p.center.x;
    dragged |= c.dragging && centerX > .68f;
    stirred |= c.p.stroke == 2 && c.p.delta.y < 0;
    visited |= 1u << c.p.mode;
}
fs::path Acceptance::capture(int frame) const {
    if (recording) {
        if (frame % 4)
            return {};
        return folder / ("take-" + std::to_string(frame / 4) + ".ppm");
    }
    if (frame == 20 || frame == 412 || (frame >= 413 && frame <= 418) || frame == 445 || frame == 479 ||
        frame == 1799)
        return folder / ("frame-" + std::to_string(frame) + ".ppm");
    return {};
}
void Acceptance::sample(int frame, const Gpu& gpu) {
    double now = glfwGetTime();
    if (frame > 140 && frame <= 400) {
        frameMs.push_back(1000 * (now - last));
        passes.push_back(gpu.ms);
        drawing.push_back(gpu.drawMs);
    }
    last = now;
}

void Acceptance::inspect(int frame, Fluid& f) {
    auto read = [&](Field which, int channels) {
        auto raw = f.gpu.read(f.fields[which].handle, VK_IMAGE_LAYOUT_GENERAL, N, N, 4 * channels);
        std::vector<float> values(raw.size() / 4);
        std::memcpy(values.data(), raw.data(), raw.size());
        if (!std::all_of(values.begin(), values.end(), [](float v) { return std::isfinite(v); })) {
            std::cerr << "non-finite field " << which << '\n';
            failures++;
        }
        return values;
    };
    auto verify = [&](bool ok, const char* name) {
        std::cout << name << " " << (ok ? "PASS" : "FAIL") << std::endl;
        if (!ok)
            failures++;
    };
    Field active = f.current ? Corrected : Dye;
    if (frame >= 20 && frame <= 23) {
        static std::vector<float> frozen;
        auto dye = read(active, 4);
        if (frame == 20) {
            verify(dye[4 * (696 * N + 320) + 2] > .5f, "mouse injection at end of stroke");
            frozen = dye;
        }
        if (frame == 21)
            verify(dye == frozen, "pause");
        if (frame == 22)
            verify(dye != frozen, "single step");
        if (frame == 23)
            verify(std::all_of(dye.begin(), dye.end(), [](float a) { return a == 0; }), "reset");
    }
    if (frame == 412 || frame == 445 || frame == 479 || frame == 1799) {
        auto vel = read(Velocity, 2), before = read(Divergence, 1), dye = read(active, 4);
        auto pressure = read(Pressure, 1), curl = read(Vorticity, 1);
        double pre = 0, post = 0, total = 0, left = 0, right = 0, leak = 0, wallError = 0;
        float cx = centerX;
        if (frame == 445)
            verify(dragged, "disk drag");
        if (frame == 479) {
            verify(stirred, "right mouse velocity");
            verify(visited == 127, "all field views");
        }
        auto solid = [&](int x, int y) {
            float a = (x + .5f) / N - cx, b = (y + .5f) / N - .51f;
            return a * a + b * b < .085f * .085f;
        };
        for (int y = 0; y < int(N); y++)
            for (int x = 0; x < int(N); x++) {
                int i = y * N + x;
                double ink = dye[4 * i] + dye[4 * i + 1] + dye[4 * i + 2];
                if (solid(x, y)) {
                    leak += ink;
                    continue;
                }
                float u = vel[2 * i], v = vel[2 * i + 1];
                if (frame != 445) {
                    if (x == N - 1 || solid(x + 1, y))
                        wallError += std::abs(u);
                    if (y == N - 1 || solid(x, y + 1))
                        wallError += std::abs(v);
                    if (x > 0 && solid(x - 1, y))
                        wallError += std::abs(vel[2 * i - 2]);
                    if (y > 0 && solid(x, y - 1))
                        wallError += std::abs(vel[2 * (i - N) + 1]);
                }
                double d = u - (x ? vel[2 * i - 2] : 0) + v - (y ? vel[2 * (i - N) + 1] : 0);
                pre += before[i] * before[i];
                post += d * d;
                total += ink;
                if (y < .42f * N)
                    (x < N / 2 ? left : right) += ink;
            }
        std::cout << "frame " << frame << " div RMS " << sqrt(pre / (N * N)) << " -> " << sqrt(post / (N * N))
                  << " | ink " << total << " above L/R " << left << "/" << right << " solid " << leak
                  << " wall error " << wallError << std::endl;
        verify(total > 500 && leak < .01 && wallError < .0001, "solid mask and boundary");
        if (frame == 412 || frame == 1799) {
            verify(post < pre && pre > 0, "projection");
            verify(left > 1000 && right > 1000, "rise and spread");
            verify(*std::max_element(curl.begin(), curl.end()) > .005f, "vorticity");
        }
        if (frame == 479)
            verify(f.gpu.size.width == 1120 && f.gpu.size.height == 780, "swapchain resize");
    }
}
bool Acceptance::report(const Gpu& gpu) {
    if (frameMs.size() != 260)
        return false;
    std::ofstream out(folder / "timings.csv");
    out << "frame,wall_ms";
    for (int i = 0; i < Stages; ++i)
        out << "," << (coupled ? phaseNames[i] : water ? liquidNames[i] : stageNames[i]);
    out << ",render\n";
    double sum = 0;
    for (size_t i = 0; i < frameMs.size(); i++) {
        out << 140 + i << "," << frameMs[i];
        for (double t : passes[i]) {
            out << "," << t;
            sum += t;
        }
        out << "," << drawing[i] << "\n";
        sum += drawing[i];
    }
    std::sort(frameMs.begin(), frameMs.end());
    double avg = std::accumulate(frameMs.begin(), frameMs.end(), 0.) / frameMs.size();
    std::cout << "Frames " << frameMs.size() << " | FPS " << 1000 / avg << " | wall avg " << avg << " p95 "
              << frameMs[246] << " | GPU avg " << sum / frameMs.size() << " ms\n"
              << "errors " << gpu.errors << " warnings " << gpu.warnings << " failures " << failures
              << std::endl;
    return out.good() && !gpu.errors && !failures;
}
