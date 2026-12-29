cmake_minimum_required(VERSION 3.25)
project(RetasSDK VERSION 1.1.0 LANGUAGES C)
include(CMakePackageConfigHelpers)
include(GNUInstallDirs)
add_library(retas_sdk INTERFACE)
set_target_properties(retas_sdk PROPERTIES EXPORT_NAME Plugin)
add_library(RetasSDK::Plugin ALIAS retas_sdk)
target_include_directories(retas_sdk INTERFACE
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(TARGETS retas_sdk EXPORT RetasSDK)
install(EXPORT RetasSDK NAMESPACE RetasSDK:: FILE RetasSDKConfig.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/RetasSDK)
write_basic_package_version_file(RetasSDKConfigVersion.cmake COMPATIBILITY SameMajorVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/RetasSDKConfigVersion.cmake" DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/RetasSDK)
install(DIRECTORY python/ DESTINATION ${CMAKE_INSTALL_DATADIR}/star-sdk/python FILES_MATCHING PATTERN "*.py")
install(DIRECTORY examples/ DESTINATION ${CMAKE_INSTALL_DATADIR}/star-sdk/examples
  FILES_MATCHING PATTERN "*.c" PATTERN "*.cpp" PATTERN "*.json.in" PATTERN "CMakeLists.txt")
install(DIRECTORY advanced-time-sheet/ DESTINATION ${CMAKE_INSTALL_DATADIR}/star-sdk/advanced-time-sheet
  FILES_MATCHING PATTERN "*.cpp" PATTERN "*.cs" PATTERN "*.json.in" PATTERN "CMakeLists.txt"
  PATTERN "README*.md" PATTERN "LICENSE.txt" PATTERN "editor.patch" PATTERN "build_editor.py")
install(FILES README.md README.zh.md operations.md operations.zh.md providers.md providers.zh.md
  editing.md editing.zh.md remote.md remote.zh.md settings.md settings.zh.md settings.schema.json
  DESTINATION ${CMAKE_INSTALL_DATADIR}/star-sdk)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_DATADIR}/star-sdk/include)
