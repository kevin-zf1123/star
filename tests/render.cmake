# Compile the public unavailable implementation directly, without the
# retas_core target's private RETAS_HAS_PLATFORM_TEXT capability definition.
add_executable(paintman_score_page_unavailable_contracts tests/score_page_unavailable_contracts.cpp src/workflow/score_page_raster.cpp)
target_link_libraries(paintman_score_page_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_score_page_unavailable_contracts COMMAND paintman_score_page_unavailable_contracts)
add_executable(paintman_text_font_unavailable_contracts tests/text_font_unavailable_contracts.cpp src/platform/text_font_backend.cpp)
target_link_libraries(paintman_text_font_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_text_font_unavailable_contracts COMMAND paintman_text_font_unavailable_contracts)
add_executable(paintman_text_light_table_unavailable_contracts tests/text_light_table_unavailable_contracts.cpp src/platform/text_font_backend.cpp)
target_link_libraries(paintman_text_light_table_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_text_light_table_unavailable_contracts COMMAND paintman_text_light_table_unavailable_contracts)
add_executable(paintman_cel_text_print_unavailable_contracts tests/cel_text_print_unavailable_contracts.cpp src/platform/text_font_backend.cpp)
target_link_libraries(paintman_cel_text_print_unavailable_contracts PRIVATE retas_core)
add_test(NAME paintman_cel_text_print_unavailable_contracts COMMAND paintman_cel_text_print_unavailable_contracts)

if(STAR_PLATFORM_TEXT)
  # Observe the birth of logical tiles even on platforms where PhotoSpider
  # maps edge planes directly. The shipped raster object has no callback.
  add_library(star_observed_tiles OBJECT src/canvas/raster/tile.cpp)
  target_link_libraries(star_observed_tiles PRIVATE retas_core ZLIB::ZLIB)
  target_compile_definitions(star_observed_tiles PRIVATE STAR_OBSERVE_RASTER_TILE=1)
  set(observed_tile_contracts
    cel_frame_print
    cel_general_layp_print
    cel_general_text_print
    cel_line_layp_print
    cel_notprint
    cel_vector_layp_print
    light_table_quality
    line_light_table
    line_reference_dpi
    paint_light_table
    paint_reference_dpi
    paint_reference_material_phase
    ruler_light_table
    shape_light_table
    temp_light_table
    vector_reference_cache_depth
    vector_reference_cache_dpi
    vector_reference_depth
    vector_reference_opacity
  )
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
    target_link_libraries(${target} PRIVATE retas_core spiderUI::spiderUI)
    if(contract IN_LIST observed_tile_contracts)
      target_sources(${target} PRIVATE $<TARGET_OBJECTS:star_observed_tiles>)
    endif()
    if(contract IN_LIST text_cli_contracts)
      target_link_libraries(${target} PRIVATE star_command_support)
      add_dependencies(${target} paintman_process)
      add_test(NAME ${target} COMMAND ${target} $<TARGET_FILE:paintman_process>)
    else()
      add_test(NAME ${target} COMMAND ${target})
    endif()
  endforeach()
endif()
