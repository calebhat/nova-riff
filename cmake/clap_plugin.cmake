# MIT License
# Copyright (c) 2026 calebhat
#
# CMake module defining the standalone NOVARiff.clap plugin target
# and its self-contained test_clap_plugin verification target.

if(TARGET nova_riff_clap)
  return()
endif()

get_filename_component(NOVA_RIFF_CLAP_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

if(EXISTS "${NOVA_RIFF_CLAP_ROOT}/third_party/clap/include/clap/clap.h")
  set(NOVA_RIFF_CLAP_INCLUDE_DIR "${NOVA_RIFF_CLAP_ROOT}/third_party/clap/include")
else()
  find_path(NOVA_RIFF_CLAP_INCLUDE_DIR NAMES clap/clap.h)
  if(NOT NOVA_RIFF_CLAP_INCLUDE_DIR)
    message(FATAL_ERROR "CLAP headers not found in third_party/clap/include or system paths")
  endif()
endif()

find_package(Threads REQUIRED)

add_library(nova_riff_clap MODULE
  "${NOVA_RIFF_CLAP_ROOT}/src/plugin/clap_entry.cpp"
  "${NOVA_RIFF_CLAP_ROOT}/src/dsp/riff_auditor.cpp"
  "${NOVA_RIFF_CLAP_ROOT}/src/dsp/articulation_classifier.cpp"
)

target_compile_features(nova_riff_clap PRIVATE cxx_std_20)
target_compile_options(nova_riff_clap PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
)
target_include_directories(nova_riff_clap PRIVATE
  "${NOVA_RIFF_CLAP_ROOT}/include"
  "${NOVA_RIFF_CLAP_ROOT}/src/dsp"
  "${NOVA_RIFF_CLAP_INCLUDE_DIR}"
)

set_target_properties(nova_riff_clap PROPERTIES
  PREFIX ""
  SUFFIX ".clap"
  OUTPUT_NAME "NOVARiff"
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
)

target_link_libraries(nova_riff_clap PRIVATE Threads::Threads)
if(UNIX AND NOT APPLE)
  target_link_libraries(nova_riff_clap PRIVATE rt dl)
endif()

enable_testing()

add_executable(test_clap_plugin
  "${NOVA_RIFF_CLAP_ROOT}/tests/test_clap_plugin.cpp"
)

add_dependencies(test_clap_plugin nova_riff_clap)
target_compile_features(test_clap_plugin PRIVATE cxx_std_20)
target_compile_options(test_clap_plugin PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
)
target_include_directories(test_clap_plugin PRIVATE
  "${NOVA_RIFF_CLAP_ROOT}/include"
  "${NOVA_RIFF_CLAP_INCLUDE_DIR}"
)
target_compile_definitions(test_clap_plugin PRIVATE
  NOVA_RIFF_BUILT_CLAP_PATH="$<TARGET_FILE:nova_riff_clap>"
)

target_link_libraries(test_clap_plugin PRIVATE Threads::Threads)
if(UNIX AND NOT APPLE)
  target_link_libraries(test_clap_plugin PRIVATE rt dl)
endif()

add_test(NAME test_clap_plugin COMMAND test_clap_plugin)

add_executable(test_articulation_classifier
  "${NOVA_RIFF_CLAP_ROOT}/tests/test_articulation_classifier.cpp"
  "${NOVA_RIFF_CLAP_ROOT}/src/dsp/articulation_classifier.cpp"
)
target_compile_features(test_articulation_classifier PRIVATE cxx_std_20)
target_compile_options(test_articulation_classifier PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
)
target_include_directories(test_articulation_classifier PRIVATE
  "${NOVA_RIFF_CLAP_ROOT}/include"
  "${NOVA_RIFF_CLAP_ROOT}/src/dsp"
)
target_link_libraries(test_articulation_classifier PRIVATE Threads::Threads)
if(UNIX AND NOT APPLE)
  target_link_libraries(test_articulation_classifier PRIVATE m)
endif()
add_test(NAME test_articulation_classifier COMMAND test_articulation_classifier)
