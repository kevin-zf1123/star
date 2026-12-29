if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "STAR and the render worker require a 64-bit target")
endif()
find_package(Threads REQUIRED)
find_package(WebP 1.6 CONFIG REQUIRED)
# Reuse the MiniZip sources shipped by the existing zlib dependency.
# Systems with a preinstalled libz generally omit the contrib directory.
if(EXISTS "${zlib_SOURCE_DIR}/contrib/minizip/zip.c")
  set(star_minizip_root "${zlib_SOURCE_DIR}/contrib/minizip")
else()
  include(FetchContent)
  FetchContent_Declare(star_zip_sources URL https://zlib.net/fossils/zlib-1.3.1.tar.gz
    SOURCE_SUBDIR contrib/minizip DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(star_zip_sources)
  set(star_minizip_root "${star_zip_sources_SOURCE_DIR}/contrib/minizip")
endif()
add_library(star_minizip STATIC
  "${star_minizip_root}/ioapi.c" "${star_minizip_root}/zip.c" "${star_minizip_root}/unzip.c")
if(WIN32)
  target_sources(star_minizip PRIVATE "${star_minizip_root}/iowin32.c")
endif()
target_compile_definitions(star_minizip PRIVATE NOCRYPT NOUNCRYPT)
target_include_directories(star_minizip SYSTEM PUBLIC "${star_minizip_root}")
target_link_libraries(star_minizip PUBLIC ZLIB::ZLIB)
add_library(retas_studio STATIC
  src/studio/media/clip_book.cpp
  src/studio/media/clip_art.cpp
  src/studio/media/clip_light.cpp
  src/studio/media/clip_look.cpp
  src/studio/media/clip_effects.cpp
  src/studio/media/clip_adjust.cpp
  src/studio/media/spider_blocks.cpp
  src/studio/media/spider.cpp
  src/studio/media/clip_frames.cpp
  src/studio/media/clip_preview.cpp
  src/studio/media/clip_media.cpp
  src/studio/media/clip_media_write.cpp
  src/studio/media/projected_image.cpp
  src/studio/media/psd_preview.cpp
  src/studio/media/psd_write.cpp
  src/studio/media/bake.cpp
  src/studio/media/clip_vectors.cpp
  src/studio/media/clip_vector_write.cpp
  src/studio/media/clip_timing.cpp
  src/studio/media/clip_mixer.cpp
  src/studio/media/clip_store.cpp
  src/studio/media/clip_update.cpp
  src/studio/media/clip_tiles.cpp
  src/studio/media/clip_write.cpp
  src/studio/media/clip.cpp
  src/io/brush/sut_material.cpp
  src/io/brush/sut_write.cpp
  src/io/brush/sut_operations.cpp
  src/tools/vector/vector_sweep.cpp
  src/tools/vector/drawing_eraser.cpp
  src/tools/vector/drawing_correction.cpp
  src/tools/vector/drawing_index.cpp
  src/tools/vector/ink_stream.cpp
  src/tools/symmetry.cpp
  src/tools/liquify_stack.cpp
  src/tools/liquify_flow.cpp
  src/tools/vector/liquify.cpp
  src/tools/vector/point_edit.cpp
  src/tools/vector/warp_curve.cpp
  src/tools/layer_actions.cpp
  src/tools/layer_selection.cpp
  src/tools/layer_merge.cpp
  src/tools/layer_eraser.cpp
  src/tools/warp_stroke.cpp
  src/studio/render/warp_gpu.cpp
  src/studio/render/effects_gpu.cpp
  src/tools/process_geometry.cpp
  src/tools/figure_path.cpp
  src/tools/ruler.cpp
  src/tools/effect_lines.cpp
  src/tools/comic_layers.cpp
  src/tools/closed_fill.cpp
  src/tools/gradient.cpp
  src/tools/process_area.cpp
  src/tools/process.cpp
  src/tools/tool_parameters.cpp
  src/tools/slide_fill.cpp
  src/tools/brush/response.cpp
  src/tools/brush/pressure.cpp
  src/tools/brush/engine.cpp
  src/tools/brush/revision.cpp
  src/tools/brush/input_filter.cpp
  src/tools/brush/tip_cache.cpp
  src/tools/brush/pattern.cpp
  src/tools/brush/edge_window.cpp
  src/tools/brush/effects.cpp
  src/tools/brush/mixing.cpp
  src/tools/brush/scatter.cpp
  src/tools/brush/smear.cpp
  src/tools/brush/taper.cpp
  src/tools/brush/reference.cpp
  src/tools/brush/plot.cpp
  src/tools/brush/shape.cpp
  src/tools/brush/ribbon.cpp
  src/tools/brush/repaint.cpp
  src/tools/brush/vector_ink.cpp
  src/tools/brush/drawing.cpp
  src/io/brush/archive.cpp
  src/studio/project/transcription.cpp
  src/studio/project/exposure.cpp
  src/studio/project/review.cpp
  src/studio/project/package.cpp
  src/studio/project/production.cpp
  src/studio/project/originals.cpp
  src/studio/project/project.cpp
  src/studio/project/files.cpp
  src/studio/project/file_rename.cpp
  src/studio/project/local_files.cpp
  src/studio/project/cut.cpp
  src/studio/project/cut_presets.cpp
  src/studio/project/catalog_text.cpp
  src/studio/project/delivery.cpp
  src/studio/project/color.cpp
  src/studio/project/media.cpp
  src/studio/project/mask_links.cpp
  src/studio/project/timeline_save.cpp
  src/studio/project/timeline_edit.cpp
  src/studio/project/timelines.cpp
  src/studio/project/stage.cpp
  src/studio/project/clip_project.cpp
  src/studio/project/spider_project.cpp
  src/studio/project/clip_transfer.cpp
  src/studio/project/film_versions.cpp
  src/studio/project/light_archive.cpp
  src/studio/project/profile.cpp
  src/studio/project/session.cpp
  src/studio/project/storage.cpp
  src/studio/project/stroke_queue.cpp
  src/studio/project/gesture.cpp
  src/studio/project/join_planes.cpp
  src/studio/project/pressure_ir.cpp
  src/studio/render/lettering.cpp
  src/studio/render/text_layout.cpp
  src/studio/render/text_shape.cpp
  src/io/brush/tool_values.cpp
  src/studio/render/content_id.cpp
  src/studio/render/exposure_gpu.cpp
  src/studio/render/motion.cpp
  src/studio/render/stage_render.cpp
  src/studio/process/memory.cpp
  src/studio/project/artwork.cpp
  src/studio/project/canvas_size.cpp
  src/studio/project/movement.cpp
  src/studio/project/transform_art.cpp
  src/studio/project/transform_lines.cpp
  src/studio/project/transform_box.cpp
  src/studio/diagnostics.cpp
  src/studio/render/projection.cpp
  src/studio/render/alignment.cpp
  src/studio/render/service.cpp
  src/studio/render/thumbnail.cpp
)
include(cmake/ExposureCompute.cmake)
target_include_directories(retas_studio PRIVATE src/studio)
set_property(SOURCE src/io/brush/sut_write.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(retas_studio PUBLIC retas_core PRIVATE spiderUI::spiderUI star_minizip ZLIB::ZLIB nlohmann_json::nlohmann_json Threads::Threads ${CMAKE_DL_LIBS})
if(TARGET Iconv::Iconv)
  target_link_libraries(retas_studio PRIVATE Iconv::Iconv)
endif()
if(WIN32)
  target_link_libraries(retas_studio PRIVATE bcrypt)
elseif(ANDROID)
  set(STAR_SQLITE_SOURCE "" CACHE PATH "Directory containing the SQLite amalgamation")
  add_library(star_sqlite STATIC "${STAR_SQLITE_SOURCE}/sqlite3.c")
  target_include_directories(star_sqlite PUBLIC "${STAR_SQLITE_SOURCE}")
  target_compile_definitions(star_sqlite PRIVATE SQLITE_OMIT_LOAD_EXTENSION SQLITE_THREADSAFE=1)
  target_link_libraries(retas_studio PRIVATE star_sqlite)
elseif(NOT APPLE)
  find_package(OpenSSL REQUIRED COMPONENTS Crypto)
  target_link_libraries(retas_studio PRIVATE OpenSSL::Crypto)
endif()
add_subdirectory(sdk)
target_link_libraries(retas_studio PUBLIC RetasSDK::Plugin)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR ANDROID)
  target_compile_definitions(retas_studio PUBLIC RETAS_MOBILE=1)
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_compile_definitions(retas_studio PUBLIC RETAS_IPAD=1)
  endif()
  target_sources(retas_studio PRIVATE src/studio/render/embedded.cpp src/studio/plugins/mobile.cpp)
else()
  add_executable(retas_render_worker src/studio/render/main.cpp)
  target_link_libraries(retas_render_worker PRIVATE retas_studio)
  add_subdirectory(sdk/examples)
  add_subdirectory(sdk/advanced-time-sheet)
  target_sources(retas_studio PRIVATE
    src/studio/process/channel.cpp src/studio/render/ipc.cpp src/studio/render/worker.cpp
    src/studio/plugins/manager.cpp src/studio/plugins/bridge.cpp src/studio/plugins/protocol.cpp
    src/studio/plugins/session.cpp src/studio/plugins/production.cpp src/studio/plugins/endpoint.cpp src/studio/plugins/companion.cpp
    src/studio/plugins/light.cpp src/studio/plugins/sheet.cpp src/studio/plugins/films.cpp src/studio/plugins/media.cpp
    src/studio/plugins/editing.cpp src/studio/plugins/paint.cpp src/studio/plugins/plane_content.cpp
    src/studio/plugins/project.cpp
    src/studio/plugins/document.cpp src/studio/plugins/artwork.cpp src/studio/plugins/extensions.cpp src/studio/plugins/timeline.cpp
    src/studio/plugins/sequence.cpp src/studio/plugins/images.cpp src/studio/plugins/tools.cpp src/studio/plugins/files.cpp
    src/studio/plugins/streams.cpp src/studio/plugins/services.cpp src/studio/plugins/preferences.cpp
    src/studio/plugins/catalog.cpp src/studio/plugins/packages.cpp src/studio/plugins/selection.cpp
    src/studio/plugins/installation.cpp)
  target_link_libraries(retas_studio PRIVATE SDL3::SDL3)
  if(WIN32)
    target_link_libraries(retas_studio PRIVATE ws2_32)
  endif()
  add_executable(star_sdk_host src/studio/plugins/batch.cpp)
  target_link_libraries(star_sdk_host PRIVATE retas_studio nlohmann_json::nlohmann_json)
  add_executable(retas_extension_host src/studio/plugins/main.cpp)
  add_dependencies(star_sdk_host retas_extension_host)
  target_link_libraries(retas_extension_host PRIVATE retas_studio)
endif()

set(studio_defaults "${CMAKE_CURRENT_SOURCE_DIR}/resources/studio/default-input.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${studio_defaults}")
file(READ "${studio_defaults}" STUDIO_FACTORY_INPUT)
configure_file(cmake/StudioInput.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/StudioInput.hpp" @ONLY)
set(studio_brush_fields "${CMAKE_CURRENT_SOURCE_DIR}/resources/studio/brush-import.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${studio_brush_fields}")
file(READ "${studio_brush_fields}" STUDIO_BRUSH_FIELDS)
configure_file(cmake/StudioBrushFields.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/StudioBrushFields.hpp" @ONLY)
find_program(STUDIO_PYTHON NAMES python3 python REQUIRED)
set(studio_locale_dir "${CMAKE_CURRENT_BINARY_DIR}/locales")
set(studio_sources)
set(studio_catalogs)
foreach(locale IN ITEMS zh-Hans en ja)
  list(APPEND studio_sources "${CMAKE_CURRENT_SOURCE_DIR}/resources/locales/${locale}.json")
  list(APPEND studio_catalogs "${studio_locale_dir}/${locale}.msgpack")
endforeach()
add_custom_command(OUTPUT ${studio_catalogs}
  COMMAND "${STUDIO_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/compile_catalogs.py" "${studio_locale_dir}" ${studio_sources}
  DEPENDS tools/compile_catalogs.py ${studio_sources} VERBATIM)
add_custom_target(studio_catalogs DEPENDS ${studio_catalogs})
install(FILES ${studio_catalogs} DESTINATION bin/locales)
if(APPLE)
  enable_language(OBJCXX)
endif()
add_library(retas_studio_frontend STATIC
  src/studio/app/sdk.cpp
  src/studio/app/sdk_workspace.cpp
  src/studio/app/sdk_ui.cpp
  src/studio/app/sdk_form.cpp
  src/studio/app/sdk_preferences.cpp
  src/studio/app/plugin_manager.cpp
  src/studio/app/plugin_table.cpp
  src/studio/app/plugin_filter.cpp
  src/studio/app/plugin_store.cpp
  src/studio/app/sdk_media.cpp
  src/studio/app/sdk_timing.cpp
  src/studio/app/file_view.cpp
  src/studio/app/clip_browser.cpp
  src/studio/app/file_rename.cpp
  src/studio/app/finish_export.cpp
  src/studio/app/image_export.cpp
  src/studio/app/image_dialog.cpp
  src/studio/app/export_menu.cpp
  src/studio/app/interchange.cpp
  src/studio/app/image_codecs.cpp
  src/studio/app/finish_artwork.cpp
  src/studio/app/finish_preview.cpp
  src/studio/app/finish_panel.cpp
  src/studio/app/batch_lines.cpp
  src/studio/app/movie_panel.cpp
  src/studio/app/movie_export.cpp
  src/studio/app/recording_store.cpp
  src/studio/app/recording.cpp
  src/studio/app/recording_panel.cpp
  src/studio/app/edit_history.cpp
  src/studio/app/edit_observers.cpp
  src/studio/app/canvas_size.cpp
  src/studio/app/animation_paper.cpp
  src/studio/media/movie_writer.cpp
  src/studio/media/animated_image.cpp
  src/studio/media/resample.cpp
  src/studio/media/recording_codec.cpp
  src/studio/media/player.cpp
  src/studio/media/stage_catalog.cpp
  src/studio/app/versions.cpp
  src/studio/app/stage_sources.cpp
  src/studio/app/stage_selector.cpp
  src/studio/app/stage_editor.cpp
  src/studio/app/stage_tracks.cpp
  src/studio/media/gallery.cpp
  src/studio/app/picture_browser.cpp
  src/studio/app/browser_rules.cpp
  src/studio/app/gallery_view.cpp
  src/studio/app/image_chooser.cpp
  src/studio/app/gallery_organizer.cpp
  src/studio/app/subview.cpp
  src/studio/app/replace.cpp
  src/studio/media/image.cpp
  src/studio/media/preview_image.cpp
  src/studio/media/decoder.cpp
  src/studio/app/home.cpp
  src/studio/app/recent_files.cpp
  src/studio/app/session.cpp
  src/studio/app/app.cpp
  src/studio/app/layout.cpp
  src/studio/app/menu.cpp
  src/studio/app/pen_controls.cpp
  src/studio/app/subtools.cpp
  src/studio/app/shelf_creation.cpp
  src/studio/app/tool_orbs.cpp
  src/studio/app/tool_palette.cpp
  src/studio/app/gradient_options.cpp
  src/studio/app/arc_tool.cpp
  src/studio/app/lettering_tool.cpp
  src/studio/app/point_input.cpp
  src/studio/app/pattern_tools.cpp
  src/studio/app/view_tools.cpp
  src/studio/app/tool_manager.cpp
  src/studio/app/process_options.cpp
  src/studio/app/process_path.cpp
  src/studio/app/film_display.cpp
  src/studio/app/pager.cpp
  src/studio/app/switches.cpp
  src/studio/app/liquid.cpp
  src/studio/app/orb_contacts.cpp
  src/studio/app/modifier_pad.cpp
  src/studio/app/eraser_options.cpp
  src/studio/app/brush_size_preview.cpp
  src/studio/app/touch.cpp
  src/studio/app/ring.cpp
  src/studio/app/bubbles.cpp
  src/studio/app/liquid_settings.cpp
  src/studio/app/text.cpp
  src/studio/app/input.cpp
  src/studio/app/key_manager.cpp
  src/studio/app/actions.cpp
  src/studio/app/shortcuts.cpp
  src/studio/app/media_panel.cpp
  src/studio/app/media_links.cpp
  src/studio/app/footage.cpp
  src/studio/app/motion.cpp
  src/studio/app/window_profile.cpp
  src/studio/app/workspace.cpp
  src/studio/app/docking.cpp
  src/studio/app/panel_menu.cpp
  src/studio/app/command_bar.cpp
  src/studio/app/command_palette.cpp
  src/studio/app/area_fill.cpp
  src/studio/app/hover_picker.cpp
  src/studio/app/palettes.cpp
  src/studio/app/shadow_sync.cpp
  src/studio/app/mask_picker.cpp
  src/studio/app/layer_controls.cpp
  src/studio/app/layers.cpp
  src/studio/app/layer_picking.cpp
  src/studio/app/filter_editor.cpp
  src/studio/app/filter_panel.cpp
  src/studio/app/filter_icons.cpp
  src/studio/app/plane_tools.cpp
  src/studio/app/display.cpp
  src/studio/app/workspace_appearance.cpp
  src/studio/app/backdrop.cpp
  src/studio/app/color_panel.cpp
  src/studio/app/icons.cpp
  src/io/brush/sut.cpp
  src/io/brush/sut_catalog.cpp
  src/studio/app/brush_book.cpp
  src/studio/app/brush_editor.cpp
  src/studio/app/brush_fields.cpp
  src/studio/app/pressure.cpp
  src/studio/app/tablets.cpp
  src/studio/app/cursor.cpp
  src/studio/app/paint_history.cpp
  src/studio/app/canvas.cpp
  src/studio/app/canvas_exposure.cpp
  src/studio/app/display_layers.cpp
  src/studio/app/color_chart.cpp
  src/studio/app/batch_panel.cpp
  src/studio/app/print.cpp
  src/studio/app/print_panel.cpp
  src/studio/app/paper_actions.cpp
  src/studio/app/selection_ui.cpp
  src/studio/app/object_tools.cpp
  src/studio/app/free_transform.cpp
  src/studio/app/reference_placement.cpp
  src/studio/app/reference_controls.cpp
  src/studio/app/reference_properties.cpp
  src/studio/app/drawing_tools.cpp
  src/studio/app/drawing_clipboard.cpp
  src/studio/app/correction_options.cpp
  src/studio/app/join_feedback.cpp
  src/studio/app/correction_range.cpp
  src/studio/app/commands.cpp
  src/studio/app/inspector.cpp
  src/studio/app/tool_properties.cpp
  src/studio/app/parameter_controls.cpp
  src/studio/app/subtool_exchange.cpp
  src/studio/app/local_tools.cpp
  src/studio/app/inspection.cpp
  src/studio/app/performance.cpp
  src/studio/app/frame_store.cpp
  src/studio/app/exposure_cache.cpp
  src/studio/app/documents.cpp
  src/studio/app/background.cpp
  src/studio/app/work_panel.cpp
  src/studio/app/tasks.cpp
  src/studio/app/save_problem.cpp
  src/studio/app/previews.cpp
  src/studio/app/light_table.cpp
  src/studio/app/film_drop.cpp
  src/studio/app/paper_deck.cpp
  src/studio/app/film.cpp
  src/studio/app/timing_edit.cpp
  src/studio/app/timeline.cpp
  src/studio/app/track_appearance.cpp
  src/studio/app/track_name.cpp
  src/studio/app/dialogs.cpp
  src/studio/app/cut_panel.cpp
  src/studio/app/cut_preset_panel.cpp
  src/studio/app/paper_form.cpp
  src/studio/app/single_paper.cpp
  src/studio/app/film_picker.cpp
  src/studio/app/sheet_images.cpp
  src/studio/app/xsheet.cpp
  src/studio/app/cues.cpp
  src/studio/app/xsheet_edit.cpp
  src/studio/app/sheet_panels.cpp
  src/studio/app/references.cpp
  src/studio/app/alignment.cpp
  src/studio/app/settings.cpp
  src/studio/app/settings_exit.cpp
  src/studio/app/config_archive.cpp
  src/studio/app/config_legacy.cpp
  src/studio/app/config_comparison.cpp
  src/studio/app/config_groups.cpp
  src/studio/app/config_options.cpp
  src/studio/app/config_apply.cpp
  src/studio/app/config_materials.cpp
  src/studio/app/config_manager.cpp
  src/studio/app/example.cpp
)
set(RETAS_STUDIO_MARKETING_VERSION "0.6.8" CACHE STRING "STAR version shown in the app and Apple bundles")
set(RETAS_STUDIO_BUILD_NUMBER "68" CACHE STRING "STAR Apple bundle build number")
set_source_files_properties(src/studio/app/app.cpp src/studio/app/main.cpp PROPERTIES COMPILE_DEFINITIONS "RETAS_STUDIO_VERSION=\"${RETAS_STUDIO_MARKETING_VERSION}\"")
add_dependencies(retas_studio_frontend studio_catalogs)
target_include_directories(retas_studio_frontend PUBLIC src/studio/app PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
option(STAR_DEVELOPER_TOOLS "Enable Studio developer panels in a non-Debug build" OFF)
target_compile_definitions(retas_studio_frontend PRIVATE
  $<$<OR:$<CONFIG:Debug>,$<BOOL:${STAR_DEVELOPER_TOOLS}>>:STAR_DEVELOPER_TOOLS=1>)
if(PAINTMAN_NATIVE_IMAGE_CODECS)
  target_compile_definitions(retas_studio_frontend PRIVATE STAR_MOVIE_JPEG=1)
endif()
target_link_libraries(retas_studio_frontend PUBLIC retas_studio spiderUI::spiderUI PRIVATE WebP::webp WebP::libwebpmux)
target_link_libraries(retas_studio_frontend PRIVATE nlohmann_json::nlohmann_json SDL3::SDL3 star_minizip)

if(NOT APPLE)
  find_package(OpenEXR 3.1.11 CONFIG QUIET)
  if(TARGET OpenEXR::OpenEXR)
    target_sources(retas_studio_frontend PRIVATE src/studio/media/exr.cpp)
    target_link_libraries(retas_studio_frontend PRIVATE OpenEXR::OpenEXR)
    target_compile_definitions(retas_studio_frontend PRIVATE STAR_USE_OPENEXR=1)
  endif()
endif()
if(APPLE)
  target_sources(retas_studio_frontend PRIVATE src/studio/app/print_apple.mm)
  set_source_files_properties(src/studio/app/print_apple.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_sources(retas_studio_frontend PRIVATE src/studio/app/trash_apple.mm)
    set_source_files_properties(src/studio/app/trash_apple.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(retas_studio_frontend PRIVATE "-framework PDFKit")
  endif()
elseif(WIN32)
  target_sources(retas_studio_frontend PRIVATE src/studio/app/print_windows.cpp)
  target_link_libraries(retas_studio_frontend PRIVATE comdlg32)
else()
  target_sources(retas_studio_frontend PRIVATE src/studio/app/print_unix.cpp)
endif()
if(WIN32)
  target_sources(retas_studio_frontend PRIVATE src/studio/media/windows.cpp)
  target_link_libraries(retas_studio_frontend PRIVATE ole32 mfplat mfreadwrite mfuuid windowscodecs)
  if(MSVC)
    target_link_libraries(retas_studio_frontend PRIVATE winsqlite3)
    target_link_libraries(retas_studio PRIVATE winsqlite3)
  else()
    find_package(SQLite3 REQUIRED)
    target_link_libraries(retas_studio_frontend PRIVATE SQLite::SQLite3)
    target_link_libraries(retas_studio PRIVATE SQLite::SQLite3)
  endif()
elseif(APPLE)
  target_link_libraries(retas_studio_frontend PRIVATE sqlite3)
  target_link_libraries(retas_studio PRIVATE sqlite3)
elseif(ANDROID)
  target_sources(retas_studio_frontend PRIVATE
    src/studio/media/portable.cpp src/studio/media/isom.cpp src/studio/media/image_unix.cpp)
  target_link_libraries(retas_studio_frontend PRIVATE star_sqlite)
  find_package(TIFF QUIET MODULE)
  if(TARGET TIFF::TIFF)
    target_compile_definitions(retas_studio_frontend PRIVATE STAR_TIFF=1)
    target_link_libraries(retas_studio_frontend PRIVATE TIFF::TIFF JPEG::JPEG ZLIB::ZLIB)
  elseif(TIFF_LIBRARY_RELEASE)
    message(FATAL_ERROR "The Android SDK is missing its TIFF decoder")
  endif()
else()
  include("${CMAKE_CURRENT_LIST_DIR}/PortableMedia.cmake")
  find_package(SQLite3 REQUIRED)
  target_link_libraries(retas_studio_frontend PRIVATE SQLite::SQLite3)
  target_link_libraries(retas_studio PRIVATE SQLite::SQLite3)
endif()
if(APPLE)
  target_sources(retas_studio_frontend PRIVATE src/studio/media/apple.mm src/studio/media/image_apple.mm src/studio/media/movie_apple.mm src/studio/media/recording_apple.mm)
  set_source_files_properties(src/studio/media/apple.mm src/studio/media/image_apple.mm src/studio/media/movie_apple.mm src/studio/media/recording_apple.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  set_target_properties(retas_studio_frontend PROPERTIES OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED ON)
  target_link_libraries(retas_studio_frontend PRIVATE "-framework AVFoundation" "-framework ImageIO" "-framework CoreMedia"
    "-framework CoreVideo" "-framework Foundation" "-framework Accelerate" "-framework VideoToolbox")
  target_link_libraries(retas_studio_frontend PRIVATE "-framework ColorSync" "-framework CoreFoundation")
elseif(NOT APPLE)
  find_path(STUDIO_LCMS_INCLUDE lcms2.h)
  find_library(STUDIO_LCMS_LIBRARY NAMES lcms2 liblcms2)
  if(STUDIO_LCMS_INCLUDE AND STUDIO_LCMS_LIBRARY)
    # An SDK prefix can also contain older UI headers. Prefer the selected
    # spiderUI target when it is built from source.
    target_include_directories(retas_studio_frontend SYSTEM PRIVATE "${STUDIO_LCMS_INCLUDE}")
    target_link_libraries(retas_studio_frontend PRIVATE "${STUDIO_LCMS_LIBRARY}")
    target_compile_definitions(retas_studio_frontend PRIVATE RETAS_USE_LCMS=1)
  endif()
endif()
set(picker_license "${CMAKE_CURRENT_SOURCE_DIR}/src/studio/extensions/hover_picker/LICENSE.txt")
set(studio_ui_license "${CMAKE_CURRENT_BINARY_DIR}/spiderUI.txt")
if(STAR_SPIDERUI_SOURCE_DIR)
  configure_file("${STAR_SPIDERUI_SOURCE_DIR}/LICENSE" "${studio_ui_license}" COPYONLY)
else()
  configure_file(external/spiderUI/LICENSE "${studio_ui_license}" COPYONLY)
endif()
if(ANDROID)
  # SDLActivity loads libmain.so and resolves SDL_main there.
  add_library(RetasStudio SHARED src/studio/app/main.cpp)
  set_target_properties(RetasStudio PROPERTIES OUTPUT_NAME "main")
else()
  add_executable(RetasStudio src/studio/app/main.cpp)
  set_target_properties(RetasStudio PROPERTIES OUTPUT_NAME "STAR")
endif()
# Track SDK headers in Xcode dependency files when rebuilding a local spiderUI install.
set_target_properties(retas_studio_frontend RetasStudio PROPERTIES NO_SYSTEM_FROM_IMPORTED ON)
option(RETAS_STUDIO_NAVIGATION_BENCH "Enable the developer-only viewport timing command" OFF)
if(RETAS_STUDIO_NAVIGATION_BENCH)
  target_sources(RetasStudio PRIVATE tests/studio/navigation_bench.cpp tests/studio/ink_bench.cpp
                                     tests/studio/pen_latency.cpp tests/studio/effects_bench.cpp)
  target_link_libraries(RetasStudio PRIVATE SDL3::SDL3 nlohmann_json::nlohmann_json)
  target_compile_definitions(RetasStudio PRIVATE RETAS_STUDIO_NAVIGATION_BENCH=1)
endif()
target_link_libraries(RetasStudio PRIVATE retas_studio_frontend)

# Each delivered program has a different entry point. Let the linker keep
# only the code reachable from it, even within a shared PhotoSpider object.
foreach(binary IN ITEMS RetasStudio retas_render_worker retas_extension_host star_sdk_host)
  if(NOT TARGET ${binary})
    continue()
  endif()
  if(APPLE)
    target_link_options(${binary} PRIVATE "$<$<CONFIG:Release>:LINKER:-dead_strip>")
  elseif(MSVC)
    target_link_options(${binary} PRIVATE "$<$<CONFIG:Release>:/OPT:REF;/OPT:ICF>")
  elseif(MINGW OR ANDROID OR CMAKE_SYSTEM_NAME MATCHES "Linux|FreeBSD")
    target_link_options(${binary} PRIVATE "$<$<CONFIG:Release>:LINKER:--gc-sections>")
  endif()
endforeach()
if(MSVC OR MINGW OR ANDROID OR CMAKE_SYSTEM_NAME MATCHES "Linux|FreeBSD")
  foreach(archive IN ITEMS retas_core retas_studio retas_studio_frontend star_photospider)
    if(MSVC)
      target_compile_options(${archive} PRIVATE "$<$<CONFIG:Release>:/Gy;/Gw>")
    else()
      target_compile_options(${archive} PRIVATE "$<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>")
    endif()
  endforeach()
endif()
if(ANDROID)
  # libmain.so is loaded by SDLActivity. Do not export the entire drawing
  # engine, codecs and C++ runtime as an app-level dynamic interface.
  set(android_exports "${CMAKE_CURRENT_LIST_DIR}/StarAndroid.map")
  target_link_options(RetasStudio PRIVATE "$<$<CONFIG:Release>:LINKER:--version-script=${android_exports},--icf=safe>")
  set_property(TARGET RetasStudio APPEND PROPERTY LINK_DEPENDS "${android_exports}")
  target_link_libraries(RetasStudio PRIVATE SDL3::SDL3 android log)
  add_custom_target(retas_studio_app DEPENDS RetasStudio studio_catalogs)
  return()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_link_libraries(RetasStudio PRIVATE SDL3::SDL3)
  # Xcode writes UIDeviceFamily from TARGETED_DEVICE_FAMILY. A direct
  # simulator build needs the same declaration in the generated plist.
  set(STAR_APPLE_FAMILY "2" CACHE STRING "Apple device family: 1 (iPhone), 2 (iPad), or 1,2 (universal)")
  if(NOT STAR_APPLE_FAMILY MATCHES "^(1|2|1,2)$")
    message(FATAL_ERROR "STAR_APPLE_FAMILY must be 1, 2 or 1,2")
  endif()
  set(STUDIO_PAD_DEVICE_FAMILY "")
  if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
    string(REPLACE "," "</integer><integer>" families "${STAR_APPLE_FAMILY}")
    set(STUDIO_PAD_DEVICE_FAMILY "<key>UIDeviceFamily</key><array><integer>${families}</integer></array>")
  endif()
  set_target_properties(RetasStudio PROPERTIES MACOSX_BUNDLE ON
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StudioPad.plist.in"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "${STAR_APPLE_FAMILY}"
    XCODE_ATTRIBUTE_SKIP_INSTALL "NO"
    XCODE_ATTRIBUTE_DEPLOYMENT_POSTPROCESSING "$<IF:$<CONFIG:Release>,YES,NO>"
    XCODE_ATTRIBUTE_STRIP_INSTALLED_PRODUCT "$<IF:$<CONFIG:Release>,YES,NO>"
    XCODE_ATTRIBUTE_STRIP_STYLE "all"
    XCODE_ATTRIBUTE_COPY_PHASE_STRIP "YES"
    XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS "YES"
    XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT "dwarf-with-dsym"
    XCODE_ATTRIBUTE_DWARF_DSYM_FOLDER_PATH "$(BUILD_DIR)/$(CONFIGURATION)$(EFFECTIVE_PLATFORM_NAME)"
    XCODE_ATTRIBUTE_INSTALL_PATH "/Applications"
    XCODE_ATTRIBUTE_GENERATE_INFOPLIST_FILE "NO"
    XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "${RETAS_STUDIO_BUILD_NUMBER}"
    XCODE_ATTRIBUTE_MARKETING_VERSION "${RETAS_STUDIO_MARKETING_VERSION}"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.retas-rebuild.studio.pad")
  set_target_properties(retas_core star_minizip retas_studio retas_studio_frontend
    PROPERTIES XCODE_ATTRIBUTE_SKIP_INSTALL "YES")
  set(studio_privacy "${CMAKE_CURRENT_SOURCE_DIR}/resources/studio/PrivacyInfo.xcprivacy")
  set_source_files_properties("${studio_privacy}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
  target_sources(RetasStudio PRIVATE "${studio_privacy}")
  set(RETAS_STUDIO_NOTICES "" CACHE PATH "Folder with third-party notices for iPad distribution")
  if(RETAS_STUDIO_NOTICES)
    file(GLOB studio_notices CONFIGURE_DEPENDS "${RETAS_STUDIO_NOTICES}/*.txt" "${RETAS_STUDIO_NOTICES}/README.ijg")
    list(FILTER studio_notices EXCLUDE REGEX "/(STAR|spiderUI|PhotoSpider|HoverPlanePicker)\\.txt$")
    set_source_files_properties(${studio_notices} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/Licenses")
    target_sources(RetasStudio PRIVATE ${studio_notices})
  endif()
  set_source_files_properties(${studio_catalogs} PROPERTIES GENERATED TRUE MACOSX_PACKAGE_LOCATION "Resources/locales")
  set_source_files_properties("${picker_license}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/Licenses/HoverPlanePicker")
  set_source_files_properties("${STAR_LICENSE}" "${STAR_PS_LICENSE}" "${studio_ui_license}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/Licenses")
  target_sources(RetasStudio PRIVATE "${STAR_LICENSE}" "${STAR_PS_LICENSE}" "${studio_ui_license}")
  target_sources(RetasStudio PRIVATE "${picker_license}")
  target_sources(RetasStudio PRIVATE ${studio_catalogs})
  set(RETAS_STUDIO_BRUSH_PRESET "" CACHE FILEPATH "Optional private brush library for iPad")
  if(RETAS_STUDIO_BRUSH_PRESET)
    configure_file("${RETAS_STUDIO_BRUSH_PRESET}" "${CMAKE_CURRENT_BINARY_DIR}/brushes.msgpack" COPYONLY)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/brushes.msgpack" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(RetasStudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/brushes.msgpack")
  endif()
  set(RETAS_STUDIO_INPUT_PRESET "" CACHE FILEPATH "Optional user input profile to bundle with an iPad build")
  if(RETAS_STUDIO_INPUT_PRESET)
    configure_file("${RETAS_STUDIO_INPUT_PRESET}" "${CMAKE_CURRENT_BINARY_DIR}/stylos-input.json" COPYONLY)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/stylos-input.json" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(RetasStudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/stylos-input.json")
  endif()
  if(CMAKE_GENERATOR STREQUAL "Xcode")
    find_program(STUDIO_RSVG rsvg-convert)
    if(STUDIO_RSVG)
      set(icons "${CMAKE_CURRENT_BINARY_DIR}/Artwork.xcassets")
      set(iconset "${icons}/AppIcon.appiconset")
      file(MAKE_DIRECTORY "${iconset}")
      configure_file(cmake/StudioIcon.json "${iconset}/Contents.json" COPYONLY)
      file(WRITE "${icons}/Contents.json" [=[{"info":{"author":"xcode","version":1}}]=])
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/studio/AppIcon.svg")
      execute_process(COMMAND "${STUDIO_RSVG}" --background-color "#1d2852"
        -w 1024 -h 1024 -o "${iconset}/Studio.png" "${CMAKE_CURRENT_SOURCE_DIR}/resources/studio/AppIcon.svg"
        COMMAND_ERROR_IS_FATAL ANY)
      set_source_files_properties("${icons}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
      target_sources(RetasStudio PRIVATE "${icons}")
      set_target_properties(RetasStudio PROPERTIES XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon")
    endif()
  endif()
  add_custom_target(retas_studio_app DEPENDS RetasStudio)
  install(TARGETS RetasStudio BUNDLE DESTINATION .)
  return()
endif()
add_dependencies(RetasStudio retas_render_worker retas_extension_host star_sdk_host star_advanced_time_sheet)
if(WIN32)
  enable_language(RC)
  string(REPLACE "." "," studio_win_version "${RETAS_STUDIO_MARKETING_VERSION}")
  configure_file(cmake/StudioWindows.rc.in "${CMAKE_CURRENT_BINARY_DIR}/StudioWindows.rc" @ONLY)
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/StudioWindows.rc" PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/studio/AppIcon.ico")
  target_sources(RetasStudio PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/StudioWindows.rc")
  set_target_properties(RetasStudio PROPERTIES WIN32_EXECUTABLE ON)
  if(MINGW)
    target_link_options(RetasStudio PRIVATE -municode)
  elseif(MSVC)
    target_link_options(RetasStudio PRIVATE /ENTRY:wmainCRTStartup)
  endif()
endif()
install(FILES "${studio_ui_license}" DESTINATION share/licenses/STAR)
install(FILES "${picker_license}" DESTINATION share/licenses/STAR/HoverPlanePicker)
install(TARGETS RetasStudio retas_render_worker retas_extension_host star_sdk_host RUNTIME DESTINATION bin)

# Keep the developer launcher in sync even when only a helper was rebuilt.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(contents "${CMAKE_CURRENT_BINARY_DIR}/STAR.app/Contents")
  configure_file(cmake/StudioInfo.plist.in "${CMAKE_CURRENT_BINARY_DIR}/StudioInfo.plist" @ONLY)
  add_custom_target(retas_studio_app
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/plugins"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${contents}/MacOS"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${contents}/Resources/Licenses"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${STAR_LICENSE}" "${contents}/Resources/Licenses/STAR.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${studio_ui_license}" "${contents}/Resources/Licenses/spiderUI.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${STAR_PS_LICENSE}" "${contents}/Resources/Licenses/PhotoSpider.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${picker_license}" "${contents}/Resources/Licenses/HoverPlanePicker.txt"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${contents}/Resources/locales"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${studio_catalogs} "${contents}/Resources/locales"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/StudioInfo.plist" "${contents}/Info.plist"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:RetasStudio>" "$<TARGET_FILE:retas_render_worker>" "$<TARGET_FILE:retas_extension_host>" "${contents}/MacOS"
    DEPENDS RetasStudio retas_render_worker retas_extension_host VERBATIM)
else()
  add_custom_target(retas_studio_app DEPENDS RetasStudio retas_render_worker retas_extension_host)
endif()

# Keep the core, project model and workbench independent. In particular an
# edit to app.hpp must not invalidate the document and renderer objects.
if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
  target_precompile_headers(retas_core PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/include/retas/document.hpp>"
    "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/include/retas/capacity.hpp>")
  # The independent PICT decoder uses its own wire rectangle and must not
  # see the document geometry declarations.
  set_source_files_properties(src/io/image/pict.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
  target_precompile_headers(retas_studio PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/include/retas/studio/project.hpp>")
  if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # clang-cl can corrupt the heap when a reference stroke is followed by
    # a multilayer eraser in this translation unit with the project PCH.
    set_source_files_properties(src/studio/project/gesture.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
  endif()
  target_precompile_headers(retas_studio_frontend PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src/studio/app/app.hpp>")
  # Media, plug-in and platform adapters have their own types. They do not
  # include the workbench and should not receive it as an implicit include.
  get_target_property(star_frontend_files retas_studio_frontend SOURCES)
  list(FILTER star_frontend_files INCLUDE REGEX "[.]cpp$")
  list(FILTER star_frontend_files EXCLUDE REGEX "^src/studio/app/")
  list(APPEND star_frontend_files src/studio/app/movie_export.cpp src/studio/app/recording_store.cpp
    src/studio/app/recording.cpp src/studio/app/print_windows.cpp)
  set_source_files_properties(${star_frontend_files} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endif()
