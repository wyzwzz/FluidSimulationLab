#include "lab.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
namespace {
// Reference MAC interpolation on interior particles, independent of GPU filtering precision.
double sampleFace(const std::vector<float>& grid, const float* p, int component) {
    int stride[] = {1, GridX, GridX * GridY};
    int base = 0;
    double frac[3];
    for (int k = 0; k < 3; ++k) {
        double coord = p[k] - (k == component ? 1. : .5);
        base += int(coord) * stride[k];
        frac[k] = coord - int(coord);
    }
    double value = 0;
    for (int corner = 0; corner < 8; ++corner) {
        int index = base;
        double weight = 1;
        for (int k = 0; k < 3; ++k) {
            bool hi = (corner & (1 << k)) != 0;
            index += hi ? stride[k] : 0;
            weight *= hi ? frac[k] : 1 - frac[k];
        }
        value += grid[4 * index + component] * weight;
    }
    return value;
}
} // namespace

void Acceptance::scriptWater(int frame, Controls& c) {
    auto& io = ImGui::GetIO();
    io.ConfigInputTrickleEventQueue = false;
    if (recording) {
        if (frame == 200)
            c.setWater(1);
        if (frame == 400)
            c.setWater(2);
        c.p.yaw += .002f;
        return;
    }
    io.AddKeyEvent(ImGuiKey_Space, frame == 405 || frame == 430 || frame == 590 || frame == 593);
    io.AddKeyEvent(ImGuiKey_N, frame == 428);
    io.AddKeyEvent(ImGuiKey_R, frame == 429);
    if (frame == 406)
        c.liquid.smoothing = 0;
    if (frame == 407)
        c.liquid.smoothing = Liquid{}.smoothing;
    if (frame == 408)
        c.liquid.absorption = 0;
    if (frame == 409)
        c.liquid.absorption = 1;
    if (frame == 410)
        c.liquid.refraction = 0;
    if (frame == 411)
        c.liquid.refraction = 1;
    for (int i = 0; i < 6; i++)
        io.AddKeyEvent(ImGuiKey(ImGuiKey_1 + i), frame == (i ? 411 + i : 417));
    if (frame >= 418 && frame <= 425)
        io.AddMousePosEvent(c.origin.x + c.side * (.40f + .01f * (frame - 418)), c.origin.y + c.side * .52f);
    io.AddMouseButtonEvent(0, frame >= 418 && frame <= 425);
    if (frame == 426)
        io.AddMouseWheelEvent(0, 1);
    if (frame == 440)
        c.setWater(1);
    if (frame == 591)
        c.liquid.foam = 0;
    if (frame == 592)
        c.liquid.foam = Liquid{}.foam;
    if (frame == 660)
        c.setWater(2);
    if (frame >= 840 && frame < 865)
        io.AddMousePosEvent(c.origin.x + c.side * (.39f + .008f * (frame - 840)), c.origin.y + c.side * .58f);
    io.AddMouseButtonEvent(1, frame >= 840 && frame < 865);
    io.AddKeyEvent(ImGuiKey_F2, frame == 900 || frame == 904);
    io.AddKeyEvent(ImGuiKey_F4, frame == 910 || frame == 914 || frame == 924);
    io.AddKeyEvent(ImGuiKey_F3, frame == 920);
    if (frame == 1000)
        c.setWater(0);
}
fs::path Acceptance::captureWater(int frame) const {
    if (recording)
        return capture3D(frame);
    if (frame == 0 || frame == 40 || frame == 68 || frame == 93 || frame == 125 || frame == 131 ||
        (frame >= 405 && frame <= 417) || frame == 427 || frame == 429 || frame == 502 || frame == 520 ||
        frame == 540 || frame == 590 || frame == 713 || frame == 735 || frame == 865 || frame == 1799)
        return folder / ("frame-" + std::to_string(frame) + ".ppm");
    return {};
}
void Acceptance::inspectWater(int frame, Fluid& f) {
    auto verify = [&](bool ok, const char* name) {
        std::cout << name << " " << (ok ? "PASS" : "FAIL") << std::endl;
        if (!ok)
            failures++;
    };
    if (frame == 902)
        verify(!f.volume, "switch to planar");
    if (frame == 912)
        verify(f.volume && !f.fire && !f.water, "switch to smoke");
    if (frame == 922)
        verify(f.fire, "switch to fire");
    if (frame == 926)
        verify(f.water && switches == 6, "return to water");
    if (!f.water)
        return;
    auto read = [&](LiquidField field, int bytes = 16) {
        return f.gpu.read(f.fields[field].handle, VK_IMAGE_LAYOUT_GENERAL, N, N, bytes);
    };
    if (frame == 39) {
        frozenDensity = read(Positions);
        frozenView = read(Speeds);
    }
    if (frame == 590)
        frozenView = read(WaterOutput, 4);
    if (frame == 591)
        verify(read(WaterOutput, 4) != frozenView, "foam contribution");
    if (frame == 592)
        verify(read(WaterOutput, 4) == frozenView, "restore foam");
    if ((frame >= 405 && frame <= 417) || frame == 427) {
        auto view = read(WaterOutput, 4);
        if (frame == 405) {
            frozenView = view;
            frozenDensity = read(Positions);
        } else if (frame == 407 || frame == 409 || frame == 411 || frame == 417)
            verify(view == frozenView, "restore water shading");
        else {
            size_t changes = 0;
            for (size_t i = 0; i < view.size(); i += 4)
                changes += memcmp(&view[i], &frozenView[i], 3) != 0;
            std::cout << "frame " << frame << " changed pixels " << changes << " ";
            verify(changes > 5000, "render response");
        }
        if (frame == 427) {
            verify(visited == 63, "six water views");
            verify(read(Positions) == frozenDensity, "pause through camera and shading changes");
        }
    }
    if (frame == 428)
        verify(read(Positions) != frozenDensity, "single step");
    if (frame == 865)
        verify(injection, "right mouse interaction");
    switch (frame) {
    case 0:
    case 40:
    case 68:
    case 125:
    case 404:
    case 429:
    case 502:
    case 540:
    case 713:
    case 735:
    case 839:
    case 865:
    case 1799:
        break;
    default:
        return;
    }
    auto floats = [&](const std::vector<unsigned char>& raw) {
        std::vector<float> data(raw.size() / 4);
        memcpy(data.data(), raw.data(), raw.size());
        if (!std::all_of(data.begin(), data.end(), [](float v) { return std::isfinite(v); }))
            verify(false, "finite GPU data");
        return data;
    };
    auto pos = floats(read(Positions)), vel = floats(read(Speeds));
    if (frame == 404) {
        auto filtered = floats(read(Surface, 8));
        auto raw = f.gpu.read(VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED, N, N, 4, 1, f.gpu.thickness.handle);
        int covered = 0, invalidPixels = 0;
        double meanThickness = 0;
        for (size_t i = 0; i < raw.size() / 4; i++) {
            uint32_t chord;
            memcpy(&chord, raw.data() + 4 * i, 4);
            float depth = filtered[2 * i];
            invalidPixels += depth < 0 || depth > 300 || (chord && depth == 0);
            covered += depth > 0;
            meanThickness += chord / 1024.;
        }
        meanThickness /= std::max(1, covered);
        std::cout << "surface pixels " << covered << " mean thickness " << meanThickness << std::endl;
        verify(!invalidPixels && covered > 150000 && meanThickness > 10 && meanThickness < 100,
               "screen depth and thickness");
    }
    size_t invalid = 0, right = 0, middle = 0;
    double x = 0, y = 0, energy = 0, bubbles = 0;
    float peak = 0;
    for (size_t i = 0; i < pos.size(); i += 4) {
        invalid += pos[i] < .199f || pos[i] > GridX - .199f || pos[i + 1] < .199f ||
                   pos[i + 1] > GridY - .199f || pos[i + 2] < .199f || pos[i + 2] > GridZ - .199f ||
                   pos[i + 3] != 1;
        x += pos[i];
        y += pos[i + 1];
        peak = std::max(peak, pos[i + 1]);
        right += pos[i] > 80;
        middle += std::abs(pos[i] - 48) < 8;
        energy += vel[i] * vel[i] + vel[i + 1] * vel[i + 1] + vel[i + 2] * vel[i + 2];
        bubbles += vel[i + 3];
    }
    constexpr double count = N * N;
    std::cout << "frame " << frame << " mean " << x / count << " " << y / count << " maxY " << peak << " right "
              << right << " center " << middle << " rmsSpeed " << sqrt(energy / count) << " foam " << bubbles
              << std::endl;
    verify(!invalid && energy / count < 156 * 156, "particle count, tank bounds and velocity");
    if (frame == 0 || frame == 429) {
        verify(x / count > 21 && x / count < 23 && y / count > 23 && y / count < 25 && energy == 0,
               "dam reset");
        return;
    }
    if (frame == 68)
        verify(right > 50000 && y / count < 18, "dam reaches far end and falls");
    if (frame == 125)
        verify(right > 200000 && peak > 45, "impact creates run-up");
    if (frame == 540)
        verify(middle > 70000 && bubbles > 100, "two fronts collide");
    if (frame == 735)
        verify(y / count < 20 && peak > 28, "drop and splash");
    if (frame == 839)
        sustained = energy;
    if (frame == 865)
        verify(energy > sustained, "stirring adds energy");
    auto grid = [&](LiquidField field, int bytes) {
        return floats(f.gpu.read(f.fields[field].handle, VK_IMAGE_LAYOUT_GENERAL, GridX, GridY, bytes, GridZ));
    };
    auto mac = grid(NewMAC, 16), div = grid(Fluxes, 8);
    if (frame == 40) {
        auto old = grid(OldMAC, 16), prevPos = floats(frozenDensity), prevVel = floats(frozenView);
        double flipError = 0, picError = 0;
        int components = 0;
        for (size_t i = 0; i < pos.size(); i += 4 * 251) {
            const auto* p = &prevPos[i];
            if (!(p[0] > 2 && p[0] < GridX - 2 && p[1] > 2 && p[1] < GridY - 2 && p[2] > 2 && p[2] < GridZ - 2))
                continue;
            for (int k = 0; k < 3; k++) {
                double pic = sampleFace(mac, p, k);
                double flip = pic + prevVel[i + k] - sampleFace(old, p, k);
                flipError += std::pow(vel[i + k] - std::lerp(pic, flip, double(Liquid{}.flip)), 2);
                picError += std::pow(vel[i + k] - pic, 2);
                ++components;
            }
        }
        std::cout << "MAC components " << components << " FLIP RMS error " << sqrt(flipError / components)
                  << " vs PIC " << sqrt(picError / components) << std::endl;
        verify(components > 5000 && flipError < .01 * picError && flipError < .001 * components,
               "FLIP velocity transfer");
    }
    double pre = 0, post = 0, residual = 0, wall = 0, wet = 0;
    for (int i = 0; i < int(GridX * GridY * GridZ); i++) {
        if (!mac[4 * i + 3])
            continue;
        wet++;
        double d = 0;
        int stride = 1;
        for (int k = 0; k < 3; k++) {
            int extent = k == 0 ? GridX : k == 1 ? GridY : GridZ;
            int index = (i / stride) % extent;
            d += mac[4 * i + k] - (index ? mac[4 * (i - stride) + k] : 0);
            if (index == extent - 1)
                wall += std::abs(mac[4 * i + k]);
            stride *= extent;
        }
        pre += div[2 * i] * div[2 * i];
        post += d * d;
        residual += std::pow(d - div[2 * i] + div[2 * i + 1], 2);
    }
    std::cout << "wet cells " << wet << " div RMS " << sqrt(pre / wet) << " -> " << sqrt(post / wet)
              << " residual " << sqrt(residual / wet) << " wall " << wall << std::endl;
    verify(wet > 100000 && wet < 220000 && wall == 0, "liquid occupancy and no wall flux");
    verify(post < pre && residual < pre, "pressure projection against density target");
}
