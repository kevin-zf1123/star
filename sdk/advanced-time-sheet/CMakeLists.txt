cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(AdvancedTimeSheet LANGUAGES CXX)
  find_package(RetasSDK 1 CONFIG REQUIRED)
  find_package(nlohmann_json 3.11 CONFIG REQUIRED)
endif()

add_library(star_advanced_time_sheet MODULE plugin.cpp)
target_compile_features(star_advanced_time_sheet PRIVATE cxx_std_20)
target_compile_definitions(star_advanced_time_sheet PRIVATE RETAS_PLUGIN_IMPLEMENTATION)
target_link_libraries(star_advanced_time_sheet PRIVATE RetasSDK::Plugin nlohmann_json::nlohmann_json)
set_target_properties(star_advanced_time_sheet PROPERTIES PREFIX "" OUTPUT_NAME "advanced-time-sheet"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugin")

if(WIN32)
  target_sources(star_advanced_time_sheet PRIVATE launch.cpp)
  target_link_libraries(star_advanced_time_sheet PRIVATE user32)
  if(MINGW)
    target_link_options(star_advanced_time_sheet PRIVATE -static)
  elseif(MSVC)
    target_compile_options(star_advanced_time_sheet PRIVATE /utf-8)
  endif()
  set(ats_grants [=[, "document.read", "timeline.write", "companion"]=])
  set(ats_launcher [=[
    {"kind":"command","id":"open","title":"打开高级摄影表 · Open editor","requiresGrants":["companion","file.read","production.read","production.write","document.read","timeline.read","timeline.write"]},
    {"kind":"button","id":"launch","title":"打开高级摄影表 · Open editor","slot":"sheet","command":"open"},
    {"kind":"button","id":"openFromTasks","title":"高级摄影表 · ATS","slot":"star.panel.assignments.footer","command":"open"},]=])
endif()
configure_file(advanced-time-sheet.json.in manifest.in @ONLY)
file(GENERATE OUTPUT "$<TARGET_FILE_DIR:star_advanced_time_sheet>/advanced-time-sheet.retas-plugin.json"
     INPUT "${CMAKE_CURRENT_BINARY_DIR}/manifest.in")
