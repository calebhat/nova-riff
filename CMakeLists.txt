cmake_minimum_required(VERSION 3.20)
project(nova_riff VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(NOVA_RIFF_USE_BLOOD "Link optional Blood static brain library when present" ON)

find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)

pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)
pkg_check_modules(PUGIXML REQUIRED IMPORTED_TARGET pugixml)

# ============================================================================
# 1. Sub-12ms 3-Lane Guitar/Bass DSP + RAM LoopComper + Signalsmith Stretcher
# ============================================================================
add_library(nova_riff_dsp STATIC
  src/dsp/dsp_engine.cpp
  src/dsp/chord_verifier.cpp
  src/dsp/loop_comper.cpp
  src/dsp/riff_auditor.cpp
  src/dsp/stem_stretcher.cpp
  src/dsp/latency_calibrator.cpp
  src/dsp/articulation_classifier.cpp
)

target_include_directories(nova_riff_dsp PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cycfi_q"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith-stretch"
)

target_compile_options(nova_riff_dsp PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
  $<$<AND:$<CXX_COMPILER_ID:GNU,Clang>,$<STREQUAL:${CMAKE_SYSTEM_PROCESSOR},x86_64>>:-mavx2>
)

target_link_libraries(nova_riff_dsp PUBLIC Threads::Threads)
if(UNIX AND NOT APPLE)
  target_link_libraries(nova_riff_dsp PUBLIC rt dl)
endif()

# ============================================================================
# 2. Optional Blood v0.0.24 Zero-Alloc Static Brain Detection
# ============================================================================
set(NOVA_RIFF_BRAIN_STATIC_LIB "")
if(NOVA_RIFF_USE_BLOOD)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/blood/nova_riff_brain/libnova_riff_brain.a")
    set(NOVA_RIFF_BRAIN_STATIC_LIB "${CMAKE_CURRENT_SOURCE_DIR}/blood/nova_riff_brain/libnova_riff_brain.a")
  elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../blood/nova_riff_brain/libnova_riff_brain.a")
    set(NOVA_RIFF_BRAIN_STATIC_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../blood/nova_riff_brain/libnova_riff_brain.a")
  endif()
endif()

if(NOVA_RIFF_BRAIN_STATIC_LIB)
  message(STATUS "NOVA Riff: Linking native Blood static brain (${NOVA_RIFF_BRAIN_STATIC_LIB})")
else()
  message(STATUS "NOVA Riff: Building with runtime dlopen + built-in C++20 brain fallback")
endif()

# ============================================================================
# 3. Guitar Pro Importer + 3D Highway Renderer + Omarchy Theme + Bitwig/PW Sync
# ============================================================================
add_library(nova_riff_ui STATIC
  src/gp_import/gp_importer.cpp
  src/ui/omarchy_theme.cpp
  src/ui/highway_renderer.cpp
  src/ui/bitwig_rpc_client.cpp
  src/ui/pipewire_capture.cpp
)

target_include_directories(nova_riff_ui PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_compile_options(nova_riff_ui PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
)

if(NOVA_RIFF_BRAIN_STATIC_LIB)
  target_compile_definitions(nova_riff_ui PUBLIC HAVE_NOVA_RIFF_BRAIN_STATIC=1)
endif()

target_link_libraries(nova_riff_ui PUBLIC
  nova_riff_dsp
  PkgConfig::SDL3
  OpenGL::GL
  PkgConfig::PIPEWIRE
  PkgConfig::LIBZIP
  PkgConfig::PUGIXML
  ZLIB::ZLIB
  Threads::Threads
)

if(NOVA_RIFF_BRAIN_STATIC_LIB)
  target_link_libraries(nova_riff_ui PUBLIC "${NOVA_RIFF_BRAIN_STATIC_LIB}")
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(nova_riff_ui PUBLIC rt dl m)
endif()

# ============================================================================
# 4. Standalone 120+ fps SDL3/OpenGL Highway Executable (nova-riff-app)
# ============================================================================
add_executable(nova_riff_app
  src/main.cpp
)

set_target_properties(nova_riff_app PROPERTIES
  OUTPUT_NAME "nova-riff-app"
)

target_compile_options(nova_riff_app PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
)

target_link_libraries(nova_riff_app PRIVATE nova_riff_ui)

# Mirror built executable into parent workspace bin/ when building inside monorepo
get_filename_component(NOVA_PARENT_REPO_BIN "${CMAKE_CURRENT_SOURCE_DIR}/../../bin" ABSOLUTE)
if(IS_DIRECTORY "${NOVA_PARENT_REPO_BIN}")
  add_custom_command(TARGET nova_riff_app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:nova_riff_app>"
            "${NOVA_PARENT_REPO_BIN}/nova-riff-app"
    COMMENT "Copying nova-riff-app to workspace bin/"
  )
endif()

# ============================================================================
# 5. Standalone MIT CLAP Plugin (NOVARiff.clap) & CTest Suite
# ============================================================================
enable_testing()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/clap_plugin.cmake" OPTIONAL)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_riff_dsp.cpp")
  add_executable(test_riff_dsp
    tests/test_riff_dsp.cpp
  )
  target_compile_options(test_riff_dsp PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
  )
  target_link_libraries(test_riff_dsp PRIVATE nova_riff_dsp)
  add_test(NAME test_riff_dsp COMMAND test_riff_dsp)
endif()

add_executable(test_gp_and_ui
  tests/test_gp_and_ui.cpp
)

target_compile_options(test_gp_and_ui PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-O3 -Wall -Wextra>
)

target_link_libraries(test_gp_and_ui PRIVATE nova_riff_ui)
add_test(NAME test_gp_and_ui COMMAND test_gp_and_ui)
