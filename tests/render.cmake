set(print_adapter_sources
  src/ui/io/print_workflow.cpp
  src/ui/io/frame_print.cpp
  src/ui/preference_settings.cpp
)

# Compile the public unavailable implementation directly, without the
# retas_core target's private RETAS_HAS_QT_TEXT capability definition.
add_executable(paintman_score_page_unavailable_contracts tests/score_page_unavailable_contracts.cpp src/workflow/score_page_raster.cpp)
target_link_libraries(paintman_score_page_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_score_page_unavailable_contracts COMMAND paintman_score_page_unavailable_contracts)
add_executable(paintman_text_font_unavailable_contracts tests/text_font_unavailable_contracts.cpp src/platform/text_font_backend.cpp)
target_link_libraries(paintman_text_font_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_text_font_unavailable_contracts COMMAND paintman_text_font_unavailable_contracts)
add_executable(paintman_text_light_table_unavailable_contracts tests/text_light_table_unavailable_contracts.cpp src/platform/text_font_backend.cpp)
target_link_libraries(paintman_text_light_table_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_text_light_table_unavailable_contracts COMMAND paintman_text_light_table_unavailable_contracts)
if(PAINTMAN_BUILD_UI)
  # Compile the unavailable producer with the real QImage adapter. This
  # covers UI builds with the independent optional font backend disabled.
  add_executable(paintman_cel_text_print_unavailable_contracts tests/cel_text_print_unavailable_contracts.cpp src/platform/text_font_backend.cpp ${print_adapter_sources})
  target_link_libraries(paintman_cel_text_print_unavailable_contracts PRIVATE retas_core Qt6::Widgets Qt6::PrintSupport)
  add_test(NAME paintman_cel_text_print_unavailable_contracts COMMAND paintman_cel_text_print_unavailable_contracts)
endif()

if(PAINTMAN_HAS_TEXT_FONT_BACKEND)
  set(print_contracts
    cel_adjust_print
    cel_frame_print
    cel_general_layp_print
    cel_general_print_depth
    cel_general_text_print
    cel_line_cache_depth_print
    cel_line_layp_print
    cel_line_print
    cel_line_print_dpi
    cel_line_print_topology
    cel_notprint
    cel_paint_cache_depth_print
    cel_paint_print
    cel_paint_print_dpi
    cel_ruler_print
    cel_shape_print
    cel_temp_cache_depth_print
    cel_temp_print
    cel_temp_print_dpi
    cel_text_print
    cel_vector_cache_depth_print
    cel_vector_layp_print
    cel_vector_print_dpi
    cel_vector_print_dpi_default
  )
  set(text_cli_contracts
    text_density
    text_display_properties
    text_font_backend
    text_image_dpi
    text_layer_conversion
    text_motion_check
    text_owner_dpi
    text_raster_export
  )
  foreach(contract
    light_table_quality
    line_light_table
    line_reference_dpi
    paint_light_table
    paint_reference_dpi
    paint_reference_material_phase
    ruler_light_table
    shape_light_table
    temp_light_table
    text_light_table
    text_plane_view
    text_view_dpi
    vector_reference_cache_depth
    vector_reference_cache_dpi
    vector_reference_depth
    vector_reference_opacity
    ${print_contracts}
    ${text_cli_contracts}
  )
    set(target paintman_${contract}_contracts)
    add_executable(${target} tests/${contract}_contracts.cpp)
    target_link_libraries(${target} PRIVATE retas_core Qt6::Gui)
    if(PAINTMAN_BUILD_UI AND contract IN_LIST print_contracts)
      target_sources(${target} PRIVATE ${print_adapter_sources})
      target_link_libraries(${target} PRIVATE Qt6::Widgets Qt6::PrintSupport)
      target_compile_definitions(${target} PRIVATE RETAS_TEST_CEL_PRINT_ADAPTER=1)
    endif()
    if(contract IN_LIST text_cli_contracts)
      add_dependencies(${target} paintman_process)
      add_test(NAME ${target} COMMAND ${target} $<TARGET_FILE:paintman_process>)
    else()
      add_test(NAME ${target} COMMAND ${target})
    endif()
  endforeach()
endif()
