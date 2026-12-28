cmake_minimum_required(VERSION 3.25)
project(RetasExample LANGUAGES C)
if(NOT TARGET RetasSDK::Plugin)
  find_package(RetasSDK 1 CONFIG REQUIRED)
endif()
add_library(retas_sample_plugin MODULE guides.c)
target_compile_features(retas_sample_plugin PRIVATE c_std_11)
target_compile_definitions(retas_sample_plugin PRIVATE RETAS_PLUGIN_IMPLEMENTATION)
target_link_libraries(retas_sample_plugin PRIVATE RetasSDK::Plugin)
set_target_properties(retas_sample_plugin PROPERTIES PREFIX "" OUTPUT_NAME "pen-guide"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins")
file(GENERATE OUTPUT "$<TARGET_FILE_DIR:retas_sample_plugin>/pen-guide.retas-plugin.json"
     INPUT "${CMAKE_CURRENT_SOURCE_DIR}/pen-guide.json.in")

# The C module above remains independently buildable without a JSON dependency.
find_package(nlohmann_json 3.11 CONFIG QUIET)
if(TARGET nlohmann_json::nlohmann_json)
  enable_language(CXX)
  # CMake generates every manifest at configure time. Consumers that scan
  # the shared directory need the library for every entry, even in targeted builds.
  add_custom_target(star_sample_providers)
  function(star_example name)
    set(target "star_sample_${name}")
    add_library(${target} MODULE "${name}.cpp")
    add_dependencies(star_sample_providers ${target})
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_definitions(${target} PRIVATE RETAS_PLUGIN_IMPLEMENTATION)
    target_link_libraries(${target} PRIVATE RetasSDK::Plugin nlohmann_json::nlohmann_json)
    set_target_properties(${target} PROPERTIES PREFIX "" OUTPUT_NAME "${name}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/providers")
    file(GENERATE OUTPUT "$<TARGET_FILE_DIR:${target}>/${name}.retas-plugin.json"
         INPUT "${CMAKE_CURRENT_SOURCE_DIR}/${name}.json.in")
  endfunction()
  star_example(workbench)
  star_example(sheet)
  star_example(media)
  star_example(pipeline)
  find_package(Threads REQUIRED)
  star_example(remote)
  target_link_libraries(star_sample_remote PRIVATE Threads::Threads)
endif()
