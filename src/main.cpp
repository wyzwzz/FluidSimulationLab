#include "lab.hpp"
#include <algorithm>
#include <iostream>

int main(int argc, char** argv) try {
    bool validation = false, vsync = false, volume = true;
    Mode spatialMode = Mode::Coupled;
    Acceptance test;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--2d" || arg == "--3d" || arg == "--fire" || arg == "--water" || arg == "--coupled") {
            volume = arg != "--2d";
            spatialMode = arg == "--coupled" ? Mode::Coupled
                          : arg == "--water" ? Mode::Water
                          : arg == "--fire"  ? Mode::Fire
                                             : Mode::Smoke;
        } else if (arg == "--validate")
            validation = true;
        else if (arg == "--vsync")
            vsync = true;
        else if ((arg == "--accept" || arg == "--record") && i + 1 < argc) {
            test.recording = arg == "--record";
            test.folder = argv[++i];
        } else
            throw std::runtime_error("Usage: FluidLab [--2d | --3d | --fire | --water | --coupled] "
                                     "[--validate] [--vsync] [--accept directory "
                                     "| --record directory]");
    }
    bool automated = !test.folder.empty();
    if (automated)
        fs::create_directories(test.folder);
    test.volume = volume;
    test.fire = spatialMode == Mode::Fire;
    test.water = spatialMode == Mode::Water;
    test.coupled = spatialMode == Mode::Coupled;
    Gpu gpu;
    gpu.init(validation, automated, vsync);
    {
        struct Experiment {
            Fluid fluid;
            Controls controls;
            Experiment(Gpu& g, Mode m) : fluid(g, m), controls(m != Mode::Planar) {}
        };
        Experiment planar(gpu, Mode::Planar), spatial(gpu, Mode::Smoke), flames(gpu, Mode::Fire),
            pool(gpu, Mode::Water), phases(gpu, Mode::Coupled);
        pool.controls.setWater(0);
        pool.controls.iterations = 88;
        flames.controls.setPreset(0);
        phases.controls.setPhases(0);
        const auto shaders = fs::absolute(argv[0]).parent_path() / "shaders";
        int frame = 0;
        while (!glfwWindowShouldClose(gpu.window)) {
            auto& [fluid, c] = !volume                        ? planar
                               : spatialMode == Mode::Coupled ? phases
                               : spatialMode == Mode::Water   ? pool
                               : spatialMode == Mode::Fire    ? flames
                                                              : spatial;
            if (!fluid.texture)
                fluid.init(shaders);
            glfwPollEvents();
            if (glfwGetKey(gpu.window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
                break;
            if (!gpu.begin())
                continue;

            if (automated) {
                test.sample(frame, gpu);
                if (test.coupled)
                    test.scriptPhases(frame, c);
                else if (test.water)
                    test.scriptWater(frame, c);
                else if (test.fire)
                    test.scriptFire(frame, c);
                else if (test.volume)
                    test.script3D(frame, c);
                else
                    test.script(frame, c, gpu);
            }
            ImGui::NewFrame();
            float fixedStep = volume ? 1.f / 60 : 1.f / 120;
            c.p.dt = automated && test.fixedStep(frame)
                         ? fixedStep
                         : std::clamp(ImGui::GetIO().DeltaTime, .00025f, 1.f / 45);
            c.draw(gpu, fluid.texture);
            if (automated)
                test.observe(c);
            if (c.reset) {
                c.p.time = 0;
                if (c.coupled)
                    c.phase.hold = c.liquid.preset != 2;
            }
            if (c.coupled && c.phase.automatic && c.p.time >= 1.65f)
                c.phase.hold = false;
            if (c.single) {
                c.paused = true;
                c.p.dt = fixedStep;
            }
            bool step = (!c.paused || c.single) && !c.reset;
            fluid.record(c.push(), c.iterations, step, c.reset);
            if (step)
                c.p.time += c.p.dt;
            c.single = c.reset = false;
            gpu.finish(automated ? (test.coupled  ? test.capturePhases(frame)
                                    : test.water  ? test.captureWater(frame)
                                    : test.fire   ? test.captureFire(frame)
                                    : test.volume ? test.capture3D(frame)
                                                  : test.capture(frame))
                                 : fs::path{});
            if (c.switchPhases || c.switchWater || c.switchFire) {
                Mode next = c.switchPhases ? Mode::Coupled : c.switchWater ? Mode::Water : Mode::Fire;
                spatialMode = volume && spatialMode == next ? Mode::Smoke : next;
                volume = true;
                ++test.switches;
            } else if (c.switchMode) {
                volume = !volume;
                ++test.switches;
            }
            if (automated) {
                if (!test.recording) {
                    if (test.coupled)
                        test.inspectPhases(frame, fluid);
                    else if (test.water)
                        test.inspectWater(frame, fluid);
                    else if (test.fire)
                        test.inspectFire(frame, fluid);
                    else if (test.volume)
                        test.inspect3D(frame, fluid);
                    else
                        test.inspect(frame, fluid);
                }
                if (++frame == test.frameCount())
                    break;
            }
        }
        gpu.wait();
        if (automated && frame != test.frameCount())
            throw std::runtime_error("Capture interrupted");
    }
    if (automated && !test.recording && !test.report(gpu))
        return 2;
    return gpu.errors ? 1 : 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
