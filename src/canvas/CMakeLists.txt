set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/effect_graph.cpp" TARGET_DIRECTORY retas_core PROPERTIES
  INCLUDE_DIRECTORIES "${PROJECT_SOURCE_DIR}/external/photospider/include"
  COMPILE_DEFINITIONS "PHOTOSPIDER_STATIC")
target_sources(retas_core PRIVATE
  adjust_render.cpp
  effect_graph.cpp
  effect_plan.cpp
  effect_render.cpp
  effect_pixels.cpp
  parallel.cpp
  cel_text_print.cpp
  gray_view.cpp
  grid.cpp
  guide.cpp
  light_table.cpp
  mask_geometry.cpp
  page_geometry.cpp
  ../tools/brush/composite.cpp
  layer_composite.cpp
  preview.cpp
  raster/byte_storage.cpp
  raster/tile.cpp
  raster/raster.cpp
  raster/resolution_raster.cpp
  raster_export.cpp
  ruler.cpp
  snap.cpp
  viewport.cpp
)
