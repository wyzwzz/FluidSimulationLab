# Studio uses one descriptor ABI across its compute stages. glslc tracks
# include dependencies per module so shader iteration stays inexpensive.
set(studio_sources
    src/studio/runtime.cpp
    src/studio/geometry.cpp
    src/studio/garden.cpp
    src/studio/studio.cpp
    src/studio/liquid.cpp
    src/studio/mesh.cpp
    src/studio/gas.cpp
    src/studio/phase.cpp
    src/studio/scheduler.cpp
)

function(studio_module source pass)
    set(out "${CMAKE_BINARY_DIR}/shaders/studio/${pass}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders/studio"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -MD -MF "${out}.d" "-DPASS_${pass}" ${ARGN}
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/studio/${source}.comp" -o "${out}"
        DEPENDS "shaders/studio/${source}.comp" DEPFILE "${out}.d" VERBATIM)
    set(outputs ${outputs} "${out}" PARENT_SCOPE)
endfunction()
foreach(pass IN ITEMS seedParticles buildLists deposit normalizeMass force divergence
                      relax restrictMG prolongMG project gather spawn rebalance trimParticles)
    studio_module(liquid ${pass})
endforeach()
studio_module(liquid gatherPacked -DPASS_gather -DPACKED)
foreach(pass IN ITEMS voxelize signDistance bodyReset bodyStep)
    studio_module(solids ${pass})
endforeach()
foreach(pass IN ITEMS sampleMass orient ellipsoids surfaceList initialDistance smoothDistance march
                      screenSplat screenX screenY screenNormal sdfView)
    studio_module(surface ${pass})
endforeach()
foreach(stage IN ITEMS vert frag)
    set(out "${CMAKE_BINARY_DIR}/shaders/studio/mesh.${stage}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/shaders/studio"
        COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -MD -MF "${out}.d"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/studio/mesh.${stage}" -o "${out}"
        DEPENDS shaders/studio/mesh.${stage} DEPFILE "${out}.d" VERBATIM)
    list(APPEND outputs "${out}")
endforeach()
foreach(pass IN ITEMS spawnWhite simulateWhite whiteSplat)
    studio_module(white ${pass})
endforeach()
studio_module(optics focus)
studio_module(optics blurFlux)
studio_module(optics refractScene)
studio_module(optics refractSceneRT -DRAY_QUERY -DPASS_refractScene)
studio_module(optics refractFire -DFLAME_REFLECTION -DPASS_refractScene)
studio_module(optics refractFireRT -DRAY_QUERY -DFLAME_REFLECTION -DPASS_refractScene)
foreach(pass IN ITEMS noiseTile shiftPages activate packPages waveLimit advection padPredict curlGas correctGas
                      padGas velocityRHS pressureTile projectGas illuminate padLight scatterLight padBounce reportGas)
    studio_module(gas ${pass})
endforeach()
foreach(pass IN ITEMS emitSparks moveSparks drawSparks renderGas compositeGas)
    studio_module(volume ${pass})
endforeach()
foreach(pass IN ITEMS matchPhase commitHeat wetWall)
    studio_module(phase ${pass})
endforeach()
studio_module(scene prefilter)
foreach(pass IN ITEMS shadow geometry)
    studio_module(scene ${pass})
    studio_module(scene ${pass}RT -DRAY_QUERY "-DPASS_${pass}")
endforeach()
foreach(pass IN ITEMS resolve reduce bloom displayA displayB)
    studio_module(post ${pass})
endforeach()
