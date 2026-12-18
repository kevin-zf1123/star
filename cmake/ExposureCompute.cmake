# The host may provide SPIR-V when the target machine has no shader compiler.
set(STAR_EXPOSURE_SPIRV "" CACHE FILEPATH "Precompiled exposure.comp SPIR-V")
set(STAR_WARP_SPIRV "" CACHE FILEPATH "Precompiled warp.comp SPIR-V")
find_program(STAR_GLSLANG NAMES glslangValidator glslang)
if(APPLE)
  find_program(STAR_SPIRV_CROSS NAMES spirv-cross)
endif()
function(star_compute_shader name variable define available)
  if((NOT STAR_GLSLANG AND NOT ${variable}) OR (APPLE AND NOT STAR_SPIRV_CROSS))
    message(STATUS "No shader for ${name}. STAR will use the CPU.")
    return()
  endif()
  set(base "${CMAKE_CURRENT_BINARY_DIR}/star_${name}")
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/src/studio/render/${name}.comp")
  if(${variable})
    set(source "${${variable}}")
    set(compile "${CMAKE_COMMAND}" -E copy_if_different "${source}" "${base}.spv")
  else()
    set(compile "${STAR_GLSLANG}" -V "${source}" -o "${base}.spv")
  endif()
  set(extra)
  set(byproducts "${base}.spv")
  if(APPLE)
    list(APPEND extra COMMAND "${STAR_SPIRV_CROSS}" "${base}.spv" --msl --msl-version 20100 --output "${base}.metal")
    list(APPEND byproducts "${base}.metal")
  endif()
  add_custom_command(OUTPUT "${base}.hpp"
    COMMAND ${compile}
    ${extra}
    COMMAND "${CMAKE_COMMAND}" "-DBASE=${base}" "-DMETAL=${APPLE}" "-DKERNEL=${name}"
            -P "${CMAKE_CURRENT_LIST_DIR}/EmbedCompute.cmake"
    DEPENDS "${source}" "${CMAKE_CURRENT_LIST_DIR}/EmbedCompute.cmake"
    BYPRODUCTS ${byproducts}
    VERBATIM)
  target_sources(retas_studio PRIVATE "${base}.hpp")
  set_source_files_properties("src/studio/render/${name}_gpu.cpp" PROPERTIES
    OBJECT_DEPENDS "${base}.hpp" COMPILE_DEFINITIONS "${define}=1")
  set(${available} TRUE PARENT_SCOPE)
endfunction()
star_compute_shader(exposure STAR_EXPOSURE_SPIRV STAR_GPU_EXPOSURE star_compute_available)
star_compute_shader(warp STAR_WARP_SPIRV STAR_GPU_WARP star_warp_available)
if(star_compute_available OR star_warp_available)
  target_include_directories(retas_studio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_link_libraries(retas_studio PRIVATE SDL3::SDL3)
endif()
