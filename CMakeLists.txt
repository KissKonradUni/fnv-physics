cmake_minimum_required(VERSION 3.25)
# Windows side: fnv_physics.dll, a 32-bit MSVC-ABI xNVSE plugin (cmake/clang-cl-x86.cmake).
project(fnv_physics LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "the game is 32-bit: configure with -DCMAKE_TOOLCHAIN_FILE=cmake/clang-cl-x86.cmake")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
# Always a PDB, also for optimised builds; frame pointers kept for CrashLogger's stack walks.
add_link_options(/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO /MANIFEST:NO)

# --- third party (pinned submodules) --------------------------------------------------------
# reflect-cpp with its bundled yyjson: JSON only.
set(REFLECTCPP_JSON ON CACHE BOOL "" FORCE)
set(REFLECTCPP_USE_BUNDLED_DEPENDENCIES ON CACHE BOOL "" FORCE)
set(REFLECTCPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(REFLECTCPP_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(REFLECTCPP_USE_VCPKG OFF CACHE BOOL "" FORCE)
add_subdirectory(external/reflect-cpp EXCLUDE_FROM_ALL)
target_compile_options(reflectcpp PRIVATE /W0)

# --- the plugin ---------------------------------------------------------------------------
add_library(fnv_physics SHARED
  src/main.cpp
  src/log.cpp
  src/paths.cpp
  src/census.cpp
  src/d3d9_hooks.cpp
  src/d3d9_slots_check.c
  src/iat.cpp
  src/report.cpp
  src/scene.cpp
  src/selftest.cpp
  src/sm3.cpp
  src/screenshot.cpp)
target_include_directories(fnv_physics PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(fnv_physics PRIVATE /W4 /Oy- -Wno-unused-parameter
  $<$<COMPILE_LANGUAGE:CXX>:/EHsc /GR- /Zc:inline>)
target_link_libraries(fnv_physics PRIVATE kernel32 user32 d3d9)
set_target_properties(fnv_physics PROPERTIES PREFIX "" OUTPUT_NAME "fnv_physics")

# --- checks -------------------------------------------------------------------------------
# reflect-cpp builds and round-trips for this target: make -C build/win reflect_smoke && tools/wine-run.sh build/win/reflect_smoke.exe
add_executable(reflect_smoke EXCLUDE_FROM_ALL tests/reflect_smoke.cpp)
target_link_libraries(reflect_smoke PRIVATE reflectcpp)
target_compile_options(reflect_smoke PRIVATE /EHsc)
