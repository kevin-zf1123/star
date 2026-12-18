# STAR embeds selected CPU primitives and the storage / operation ABI. Keep
# the compiler, providers, module loader entry points and the stock operation
# catalogue out of the client. The same sources build for the render worker.
function(star_add_photospider root)
  if(NOT EXISTS "${root}/cmake/KernelComponents.cmake")
    message(FATAL_ERROR "PhotoSpider is missing. Run git submodule update --init -- external/photospider")
  endif()
  find_package(Threads REQUIRED)
  include("${root}/cmake/KernelComponents.cmake")
  set(sources ${ps_data_sources} ${ps_model_sources} ${ps_operation_runtime_sources}
    ${ps_plugin_host_sources}
    plugins/ops/01-numeric/comparison_profiles.cpp
    plugins/ops/01-numeric/sequence_profiles.cpp
    plugins/ops/02-format-color/rgb_basis_math.cpp
    plugins/ops/03-generation/runtime.cpp
    plugins/ops/04-mask-morphology/common.cpp
    plugins/ops/04-mask-morphology/flood.cpp
    plugins/ops/04-mask-morphology/gaps.cpp
    plugins/ops/04-mask-morphology/morphology.cpp
    plugins/ops/08-transform/common.cpp
    plugins/ops/common/domain/tensor_description.cpp
    plugins/ops/common/domain/exact_numeric.cpp
    plugins/ops/common/domain/numeric_color_description.cpp
    plugins/ops/common/domain/rgb_geometry.cpp
    plugins/ops/common/domain/rgb_geometry_codec.cpp
    plugins/ops/common/domain/transfer_definition.cpp)
  list(TRANSFORM sources PREPEND "${root}/")
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # Clang 18 with libstdc++ 14 can cache a false default-constructibility
    # result for the nested QueryStorage before its enclosing class is complete.
    # Pass a value to optional::emplace in the build tree only.
    set(registry "${root}/sdk/operation/operation_registry.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${registry}")
    file(READ "${registry}" registry_source)
    string(REPLACE "cache.emplace();" "cache.emplace(QueryStorage{});" portable_registry "${registry_source}")
    if(NOT registry_source STREQUAL portable_registry)
      set(generated "${CMAKE_CURRENT_BINARY_DIR}/star_operation_registry.cpp")
      file(CONFIGURE OUTPUT "${generated}" CONTENT "${portable_registry}" @ONLY)
      list(REMOVE_ITEM sources "${registry}")
      list(APPEND sources "${generated}")
    endif()
  endif()
  # The NDK appends its upstream URL and Git revision to the Clang banner.
  # Keep the compiler version within the numeric operator's fixed diagnostic
  # field. Leave the field bound, code generation and other sources intact.
  if(ANDROID)
    set_source_files_properties(
      "${root}/plugins/ops/01-numeric/comparison_profiles.cpp"
      "${root}/plugins/ops/01-numeric/sequence_profiles.cpp"
      PROPERTIES COMPILE_DEFINITIONS "__clang_version__=\"${CMAKE_CXX_COMPILER_VERSION} (Android NDK)\""
                 COMPILE_OPTIONS "-Wno-builtin-macro-redefined")
  endif()
  add_library(star_photospider STATIC ${sources} src/canvas/process.cpp)
  if(WIN32 AND MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # lld-link is invoked directly by Ninja. The MSVC CRT has neither the
    # Clang 128-bit integer helpers nor the x86 CPU feature dispatcher.
    include(FetchContent)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/tools/ci/sources.json" pins)
    string(JSON rt_url GET "${pins}" compiler-rt url)
    string(JSON rt_digest GET "${pins}" compiler-rt sha256)
    FetchContent_Declare(star_compiler_rt URL "${rt_url}" URL_HASH "SHA256=${rt_digest}"
      SOURCE_SUBDIR star_builtins_only DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(star_compiler_rt)
    set(builtins cpu_model/x86.c divti3.c udivti3.c modti3.c umodti3.c udivmodti4.c
      floattidf.c floatuntidf.c fixdfti.c fixunsdfti.c clzti2.c)
    list(TRANSFORM builtins PREPEND "${star_compiler_rt_SOURCE_DIR}/lib/builtins/")
    add_library(star_compiler_builtins STATIC ${builtins})
    target_link_libraries(star_photospider PUBLIC star_compiler_builtins)
    install(FILES "${star_compiler_rt_SOURCE_DIR}/LICENSE.TXT" DESTINATION share/licenses/STAR RENAME LLVM.txt)
  endif()
  set_target_properties(star_photospider PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
  target_include_directories(star_photospider SYSTEM PRIVATE
    "${root}" "${root}/include" "${root}/src/lib"
    "${root}/plugins/ops" "${root}/plugins/ops/include")
  target_compile_definitions(star_photospider PRIVATE PHOTOSPIDER_STATIC PHOTOSPIDER_OPS_SDK_STATIC)
  if(MSVC)
    target_compile_options(star_photospider PRIVATE /utf-8 /fp:strict)
  else()
    target_compile_options(star_photospider PRIVATE -fno-fast-math -ffp-contract=off)
  endif()
  target_link_libraries(star_photospider PUBLIC Threads::Threads PRIVATE ${CMAKE_DL_LIBS})
endfunction()
set(STAR_PS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/external/photospider")
star_add_photospider("${STAR_PS_ROOT}")
set(STAR_PS_LICENSE "${CMAKE_CURRENT_BINARY_DIR}/PhotoSpider.txt")
configure_file("${STAR_PS_ROOT}/LICENSE" "${STAR_PS_LICENSE}" COPYONLY)
