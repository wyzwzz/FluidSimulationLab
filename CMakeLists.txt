cmake_minimum_required(VERSION 3.24)
project(FluidSimulationLab LANGUAGES C CXX)
# CMake 3.26 can decode the UTF-8 MSVC probe using code page 936.
if(MSVC AND CMAKE_CL_SHOWINCLUDES_PREFIX MATCHES "^娉ㄦ剰")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:  ")
endif()
find_package(Vulkan 1.3 REQUIRED COMPONENTS glslc)
include(FetchContent)
set(GLFW_BUILD_EXAMPLES OFF)
set(GLFW_BUILD_TESTS OFF)
set(GLFW_BUILD_DOCS OFF)
set(GLFW_INSTALL OFF)
function(lab_dependency name url hash)
    if(EXISTS "${CMAKE_BINARY_DIR}/${name}.zip")
        set(url "${CMAKE_BINARY_DIR}/${name}.zip")
    endif()
    FetchContent_Declare(${name} URL "${url}" URL_HASH SHA256=${hash})
    FetchContent_MakeAvailable(${name})
    set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()
lab_dependency(glfw https://codeload.github.com/glfw/glfw/zip/refs/tags/3.4
    a133ddc3d3c66143eba9035621db8e0bcf34dba1ee9514a9e23e96afd39fd57a)
lab_dependency(imgui https://codeload.github.com/ocornut/imgui/zip/refs/tags/v1.91.9b
    fd37507c8476a6d14cc7c4b352401f31bcbd0f0d995d35390811e968c466f46e)
add_library(ui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)
target_include_directories(ui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(ui PUBLIC glfw Vulkan::Vulkan)
target_compile_definitions(ui PUBLIC GLFW_INCLUDE_NONE NOMINMAX)

set(passes advect curl force divergence pressure project transport correct display)
foreach(pass IN LISTS passes)
    set(out "${CMAKE_BINARY_DIR}/shaders/${pass}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -DPASS_${pass}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fluid.comp" -o "${out}"
        DEPENDS shaders/fluid.comp VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
foreach(pass IN LISTS passes ITEMS lighting)
    set(out "${CMAKE_BINARY_DIR}/shaders/volume-${pass}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -DPASS_${pass}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/volume.comp" -o "${out}"
        DEPENDS shaders/volume.comp shaders/render.glsl shaders/skip.glsl VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
foreach(pass IN LISTS passes ITEMS react lighting bloom composite)
    set(out "${CMAKE_BINARY_DIR}/shaders/fire-${pass}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -DFIRE -DPASS_${pass}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/volume.comp" -o "${out}"
        DEPENDS shaders/volume.comp shaders/render.glsl shaders/skip.glsl shaders/combustion.glsl shaders/fire_render.glsl
        VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
set(liquid_passes groupGrid groupScreen seed clearGrid scatter normalize flux poisson gradient gather clearScreen splat blurX blurY shade)
foreach(pass IN LISTS liquid_passes)
    set(out "${CMAKE_BINARY_DIR}/shaders/water-${pass}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -DPASS_${pass}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/water.comp" -o "${out}"
        DEPENDS shaders/water.comp shaders/surface.glsl VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
foreach(pass IN LISTS liquid_passes ITEMS interact gasDiv gasSolve gasProject compositePhases)
    set(out "${CMAKE_BINARY_DIR}/shaders/phase-${pass}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -DPHASES -DPASS_${pass}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/water.comp" -o "${out}"
        DEPENDS shaders/water.comp shaders/surface.glsl shaders/phases.glsl shaders/phase_render.glsl shaders/skip.glsl VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
foreach(kind IN ITEMS FIRE SMOKE PHASES)
    set(out "${CMAKE_BINARY_DIR}/shaders/occupancy-${kind}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -D${kind}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/occupancy.comp" -o "${out}"
        DEPENDS shaders/occupancy.comp VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
add_custom_target(shaders DEPENDS ${outputs})
add_executable(FluidLab src/main.cpp src/gpu.cpp src/fluid.cpp src/ui.cpp src/acceptance.cpp src/volume_acceptance.cpp src/fire_acceptance.cpp src/water_acceptance.cpp src/phase_acceptance.cpp)
add_dependencies(FluidLab shaders)
target_compile_features(FluidLab PRIVATE cxx_std_20)
target_link_libraries(FluidLab PRIVATE ui)
if(MSVC)
    target_compile_options(FluidLab PRIVATE /W4 /utf-8 /permissive- /EHsc)
endif()
set_target_properties(FluidLab PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}>")
