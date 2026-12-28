#include "lab.hpp"
#include <algorithm>
#include <iostream>

int main(int argc, char** argv) try {
    bool validation = false, vsync = false;
    Acceptance test;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--validate")
            validation = true;
        else if (arg == "--vsync")
            vsync = true;
        else if ((arg == "--accept" || arg == "--record") && i + 1 < argc) {
            test.recording = arg == "--record";
            test.folder = argv[++i];
        } else
            throw std::runtime_error(
                "Usage: FluidLab [--validate] [--vsync] [--accept directory | --record directory]");
    }
    bool automated = !test.folder.empty();
    if (automated)
        fs::create_directories(test.folder);
    Gpu gpu;
    gpu.init(validation, automated, vsync);
    {
        Fluid fluid(gpu);
        fluid.init(fs::absolute(argv[0]).parent_path() / "shaders");
        Controls c;
        int frame = 0;
        while (!glfwWindowShouldClose(gpu.window)) {
            glfwPollEvents();
            if (glfwGetKey(gpu.window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
                break;
            if (!gpu.begin())
                continue;

            if (automated) {
                test.sample(frame, gpu);
                test.script(frame, c, gpu);
            }
            ImGui::NewFrame();
            c.p.dt = automated ? 1.f / 120.f : std::clamp(ImGui::GetIO().DeltaTime, .00025f, 1.f / 45);
            c.draw(gpu, fluid.texture);
            if (automated)
                test.observe(c);
            if (c.reset)
                c.p.time = 0;
            if (c.single) {
                c.paused = true;
                c.p.dt = 1.f / 120;
            }
            bool step = (!c.paused || c.single) && !c.reset;
            fluid.record(c.p, c.iterations, step, c.reset);
            if (step)
                c.p.time += c.p.dt;
            c.single = c.reset = false;
            gpu.finish(automated ? test.capture(frame) : fs::path{});
            if (automated) {
                if (!test.recording)
                    test.inspect(frame, fluid);
                if (++frame == (test.recording ? 1200 : 1800))
                    break;
            }
        }
        gpu.wait();
    }
    if (automated && !test.recording && !test.report(gpu))
        return 2;
    return gpu.errors ? 1 : 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
