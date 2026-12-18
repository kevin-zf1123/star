add_executable(paintman_inspect src/cli/inspect.cpp)
target_link_libraries(paintman_inspect PRIVATE retas_core)

add_executable(paintman_process
  src/cli/process.cpp
  src/cli/color_process.cpp
  src/cli/batch_workflow.cpp
  src/cli/score_workflow.cpp
  src/cli/score_audio.cpp
  src/cli/cut_swf_export.cpp
  src/cli/pressure_workflow.cpp
)
target_link_libraries(paintman_process PRIVATE retas_core)
