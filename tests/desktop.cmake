add_executable(paintman_png_document_contracts tests/png_document_contracts.cpp src/ui/io/text_render.cpp src/ui/io/document_io.cpp src/ui/io/image_io.cpp src/ui/io/svd_import_settings.cpp src/ui/preference_settings.cpp)
target_include_directories(paintman_png_document_contracts PRIVATE src/ui)
target_link_libraries(paintman_png_document_contracts PRIVATE retas_core Qt6::Widgets ZLIB::ZLIB)
add_test(NAME paintman_png_document_contracts COMMAND paintman_png_document_contracts)
add_executable(paintman_canvas_contracts tests/canvas_contracts.cpp)
target_include_directories(paintman_canvas_contracts PRIVATE src/ui)
target_link_libraries(paintman_canvas_contracts PRIVATE paintman_ui)
add_test(NAME paintman_canvas_contracts COMMAND paintman_canvas_contracts -platform offscreen)
add_executable(paintman_document_io_contracts tests/document_io_contracts.cpp src/ui/io/text_render.cpp src/ui/io/document_io.cpp src/ui/io/image_io.cpp src/ui/io/svd_import_settings.cpp src/ui/preference_settings.cpp)
target_include_directories(paintman_document_io_contracts PRIVATE src/ui)
target_link_libraries(paintman_document_io_contracts PRIVATE retas_core Qt6::Widgets)
add_test(NAME paintman_document_io_contracts COMMAND paintman_document_io_contracts -platform offscreen)
add_executable(paintman_color_replace_ui_contracts tests/color_replace_ui_contracts.cpp)
target_link_libraries(paintman_color_replace_ui_contracts PRIVATE paintman_ui)
add_test(NAME paintman_color_replace_ui_contracts COMMAND paintman_color_replace_ui_contracts -platform offscreen)
add_executable(paintman_plane_split_ui_contracts tests/plane_operation_contracts.cpp)
target_compile_definitions(paintman_plane_split_ui_contracts PRIVATE PAINTMAN_PLANE_SPLIT_UI_CONTRACTS)
target_link_libraries(paintman_plane_split_ui_contracts PRIVATE paintman_ui)
add_test(NAME paintman_plane_split_ui_contracts COMMAND paintman_plane_split_ui_contracts -platform offscreen)
set(offscreen_contracts
  paintman_canvas_contracts
  paintman_color_replace_ui_contracts
  paintman_document_io_contracts
  paintman_plane_split_ui_contracts
)
foreach(contract
    airbrush_effect_ui
    transform_ui
    consecutive_fill_ui
    frame_move_ui
    vanishing_point_move_ui
    new_cut_ui
    preferences_ui
    selection_clipboard_workflow_ui
    tool_option_ui
    layer_plane_ui
    text_tool_ui
    light_move_ui
    file_workflow_ui
    select_rect_ui
    select_trace_ui
    select_trace_options
    png_export_ui
    png_export
    eraser_ui
    eraser_options
    clipboard_paste_ui
    raster_stroke_provider_ui
    raster_stroke_ui
    raster_stroke_options
    select_wand_ui
    clipboard_ui
    preview_ui
    palette_ui
    color_chart_ui
    sequence_reference
    color_replace_source
    production_ui
    menu_edit_ui
    line_edit_ui
    joint_line_storage_ui
    selection_ui
    select_lasso_ui
    fill_options_ui
    line_color_ui
    line_color_geometry
    line_volume_options
    line_volume_ui
    joint_line_options
    joint_line_ui
    close_fill_geometry
    spuit_ui
    layer_move_ui
    layer_move_gesture
    grid_settings_ui
    guide_ui
    guide_edit_ui
    snap_ui
    layer_selection_ui
    filter_tool_options
    filter_tool_ui
    filter_selection_ui
    gaussian_ui
    light_table
    workspace
    workspace_ux
    layer_accessibility
    swap_ui
)
  add_executable(paintman_${contract}_contracts tests/${contract}_contracts.cpp)
  target_link_libraries(paintman_${contract}_contracts PRIVATE paintman_ui)
  list(APPEND offscreen_contracts paintman_${contract}_contracts)
  add_test(NAME paintman_${contract}_contracts COMMAND paintman_${contract}_contracts -platform offscreen)
endforeach()
# Only this contract uses QPA to activate accessibility in the offscreen
# fixture. Production UI depends exclusively on the public Qt API.
target_link_libraries(paintman_layer_accessibility_contracts PRIVATE Qt6::GuiPrivate)
if(APPLE)
  enable_language(OBJCXX)
  target_sources(paintman_file_workflow_ui_contracts PRIVATE tests/print_cocoa_dialogs.mm)
  target_link_libraries(paintman_file_workflow_ui_contracts PRIVATE "-framework AppKit")
  target_sources(paintman_workspace_contracts PRIVATE tests/workspace_cocoa_observer.mm)
  target_link_libraries(paintman_workspace_contracts PRIVATE "-framework AppKit")
  set_target_properties(paintman_workspace_contracts PROPERTIES
    OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED YES OBJCXX_EXTENSIONS NO)
  set_tests_properties(${offscreen_contracts} PROPERTIES ENVIRONMENT "QT_PLUGIN_PATH=${_qt_prefix}/share/qt/plugins")
endif()
