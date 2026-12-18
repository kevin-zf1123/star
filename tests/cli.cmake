add_test(NAME paintman_cli_unicode COMMAND "${CMAKE_COMMAND}"
  "-DINSPECT=$<TARGET_FILE:paintman_inspect>"
  "-DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/brush_b_guard_repair.cel"
  "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-unicode"
  -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_unicode.cmake")
if(NOT PAINTMAN_BUILD_UI AND NOT RETAS_BUILD_STUDIO)
  find_package(Qt6 6.9 QUIET COMPONENTS Core)
endif()
if(TARGET Qt6::Core)
  foreach(contract
    adjust_render_cli
    batch_locale
    batch_set_catalog
    batch_set_process_cli
    batch_workflow_cli
    cel_folder
    color_workflow_cli
    cut_folder
    cut_folder_model_path
    cut_folder_root
    cut_folder_root_children
    cut_folder_root_load
    cut_folder_root_manager
    cut_folder_swf_export
    document_geometry_process_cli
    document_resolution_process_cli
    eps_export_cli
    fit_camera_frame
    floating_transform_process_cli
    frame_move_process_cli
    gray_view
    management_file
    mn6_archive
    model_thumbnail
    move_plane
    native_batch_set_preferences
    native_preference_host
    native_preference_owner
    page_geometry_process_cli
    paper_setting
    pressure_setting_cli
    process_cli
    raster_export_cli
    score_csv_process_cli
    score_page_export
    score_sound_process_cli
    score_swf_export
    score_workflow_cli
    selection_layer_bridge_process_cli
    stamp_process_cli
    swf_export_cli
    transform_command
    vanishing_point_move_process_cli
    vector_document_geometry_process_cli
  )
    set(target paintman_${contract}_contracts)
    add_executable(${target} tests/${contract}_contracts.cpp)
    target_link_libraries(${target} PRIVATE retas_core Qt6::Core)
    add_dependencies(${target} paintman_process)
    add_test(NAME ${target} COMMAND ${target} $<TARGET_FILE:paintman_process>)
  endforeach()

  target_compile_definitions(paintman_process_cli_contracts PRIVATE PAINTMAN_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
  add_test(NAME paintman_vector_producer_process_cli_contracts COMMAND paintman_process_cli_contracts $<TARGET_FILE:paintman_process> --vector-producers)
  target_sources(paintman_cut_folder_swf_export_contracts PRIVATE tests/swf_export_fixture.cpp)
  target_sources(paintman_score_swf_export_contracts PRIVATE tests/swf_export_fixture.cpp)
  target_sources(paintman_swf_export_cli_contracts PRIVATE tests/swf_export_fixture.cpp)
  target_link_libraries(paintman_cut_folder_swf_export_contracts PRIVATE ZLIB::ZLIB)
  target_link_libraries(paintman_score_swf_export_contracts PRIVATE ZLIB::ZLIB)
  target_link_libraries(paintman_swf_export_cli_contracts PRIVATE ZLIB::ZLIB)
  target_link_libraries(paintman_eps_export_cli_contracts PRIVATE ZLIB::ZLIB)
  target_link_libraries(paintman_process_cli_contracts PRIVATE ZLIB::ZLIB)
  target_link_libraries(paintman_vector_document_geometry_process_cli_contracts PRIVATE ZLIB::ZLIB)
endif()
