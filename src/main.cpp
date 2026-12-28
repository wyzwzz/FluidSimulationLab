#include "lab.hpp"
#include <algorithm>
#include <iostream>

int main(int argc, char** argv) try {
    bool validation = false, vsync = false, volume = true;
    Acceptance test;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--2d" || arg == "--3d")
            volume = arg == "--3d";
        else if (arg == "--validate")
            validation = true;
        else if (arg == "--vsync")
            vsync = true;
        else if ((arg == "--accept" || arg == "--record") && i + 1 < argc) {
            test.recording = arg == "--record";
            test.folder = argv[++i];
        } else
            throw std::runtime_error("Usage: FluidLab [--2d | --3d] [--validate] [--vsync] [--accept directory "
                                     "| --record directory]");
    }
    bool automated = !test.folder.empty();
    if (automated)
        fs::create_directories(test.folder);
    test.volume = volume;
    Gpu gpu;
    gpu.init(validation, automated, vsync);
    {
        Fluid planar(gpu, false), spatial(gpu, true);
        Controls controls2D(false), controls3D(true);
        const auto shaders = fs::absolute(argv[0]).parent_path() / "shaders";
        int frame = 0;
        while (!glfwWindowShouldClose(gpu.window)) {
            Fluid& fluid = volume ? spatial : planar;
            Controls& c = volume ? controls3D : controls2D;
            if (!fluid.texture)
                fluid.init(shaders);
            glfwPollEvents();
            if (glfwGetKey(gpu.window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
                break;
            if (!gpu.begin())
                continue;

            if (automated) {
                test.sample(frame, gpu);
                if (test.volume)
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
            if (c.reset)
                c.p.time = 0;
            if (c.single) {
                c.paused = true;
                c.p.dt = fixedStep;
            }
            bool step = (!c.paused || c.single) && !c.reset;
            fluid.record(c.p, c.iterations, step, c.reset);
            if (step)
                c.p.time += c.p.dt;
            c.single = c.reset = false;
            gpu.finish(automated ? (test.volume ? test.capture3D(frame) : test.capture(frame)) : fs::path{});
            if (c.switchMode) {
                volume = !volume;
                ++test.switches;
            }
            if (automated) {
                if (!test.recording) {
                    if (test.volume)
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
