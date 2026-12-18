# Ninja 1.12 can use UTF-8 on Windows even when the system code page is
# different. Probe the compiler in that encoding so non-English /showIncludes
# lines become dependency edges, not build log text.
if(NOT (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND CMAKE_GENERATOR MATCHES "^Ninja"))
  return()
endif()
execute_process(COMMAND "${CMAKE_MAKE_PROGRAM}" -t wincodepage
  OUTPUT_VARIABLE _ninja_encoding ERROR_QUIET)
if(_ninja_encoding MATCHES "UTF-8")
  set(_probe "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/msvc-include-probe")
  file(MAKE_DIRECTORY "${_probe}")
  file(WRITE "${_probe}/dependency.hpp" "\n")
  file(WRITE "${_probe}/include.cpp" "#include \"dependency.hpp\"\n")
  execute_process(COMMAND "${CMAKE_CXX_COMPILER}" /nologo /showIncludes /c include.cpp
    WORKING_DIRECTORY "${_probe}" OUTPUT_VARIABLE _lines ERROR_QUIET
    ENCODING UTF-8 RESULT_VARIABLE _status)
  if(_status EQUAL 0 AND _lines MATCHES "([^\r\n]*: +)[a-zA-Z]:[^\r\n]*dependency\\.hpp")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_1}")
    set(CMAKE_C_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_1}")
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_1}")
  endif()
  unset(_status)
  unset(_lines)
  unset(_probe)
endif()
unset(_ninja_encoding)
