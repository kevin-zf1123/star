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
