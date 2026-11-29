cmake_minimum_required(VERSION 3.25)
# Windows side: fnv_physics.dll, a 32-bit MSVC-ABI xNVSE plugin (cmake/clang-cl-x86.cmake).
project(fnv_physics LANGUAGES C CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "the game is 32-bit: configure with -DCMAKE_TOOLCHAIN_FILE=cmake/clang-cl-x86.cmake")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
# Always a PDB, also for optimised builds; frame pointers kept for CrashLogger's stack walks.
# /PDBALTPATH: the DLL names its PDB without the build folder's path
add_link_options(/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO /MANIFEST:NO "/PDBALTPATH:%_PDB%")

# --- third party (pinned submodules) --------------------------------------------------------
# reflect-cpp with its bundled yyjson: JSON only.
set(REFLECTCPP_JSON ON CACHE BOOL "" FORCE)
set(REFLECTCPP_USE_BUNDLED_DEPENDENCIES ON CACHE BOOL "" FORCE)
set(REFLECTCPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(REFLECTCPP_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(REFLECTCPP_USE_VCPKG OFF CACHE BOOL "" FORCE)
add_subdirectory(external/reflect-cpp EXCLUDE_FROM_ALL)
target_compile_options(reflectcpp PRIVATE /W0)

# Dear ImGui: core, the D3D9 renderer and the Win32 backend (key translation only).
set(IMGUI_DIR ${CMAKE_SOURCE_DIR}/external/imgui)
add_library(imgui STATIC
  ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp ${IMGUI_DIR}/imgui_tables.cpp
  ${IMGUI_DIR}/imgui_widgets.cpp
  ${IMGUI_DIR}/backends/imgui_impl_dx9.cpp ${IMGUI_DIR}/backends/imgui_impl_win32.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
# no IME, no system clipboard helpers beyond Win32's own; nothing reads imgui.ini
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS
  IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_options(imgui PRIVATE /W0 /EHsc)

# --- the plugin ---------------------------------------------------------------------------
add_library(fnv_physics SHARED
  src/actors.cpp
  src/census.cpp
  src/config.cpp
  src/d3d9_hooks.cpp
  src/deform.cpp
  src/hotkey.cpp
  src/d3d9_slots_check.c
  src/iat.cpp
  src/input_filter.cpp
  src/log.cpp
  src/main.cpp
  src/overlay.cpp
  src/patch.cpp
  src/paths.cpp
  src/profile_defaults.cpp
  src/profile_edit.cpp
  src/report.cpp
  src/resources.rc
  src/scene.cpp
  src/screenshot.cpp
  src/selftest.cpp
  src/sm3.cpp
  src/softbody.cpp
  src/store.cpp
  src/ui.cpp
  src/ui_physics.cpp
  src/ui_widgets.cpp
  src/world.cpp)
target_include_directories(fnv_physics PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_options(fnv_physics PRIVATE /W4 /Oy- -Wno-unused-parameter
  $<$<COMPILE_LANGUAGE:CXX>:/EHsc /GR- /Zc:inline>)
target_link_libraries(fnv_physics PRIVATE imgui reflectcpp kernel32 user32 d3d9 dinput8 dxguid)
set_target_properties(fnv_physics PROPERTIES PREFIX "" OUTPUT_NAME "fnv_physics")

# --- checks -------------------------------------------------------------------------------
# reflect-cpp builds and round-trips for this target: make -C build/win reflect_smoke && tools/wine-run.sh build/win/reflect_smoke.exe
add_executable(reflect_smoke EXCLUDE_FROM_ALL tests/reflect_smoke.cpp)
target_link_libraries(reflect_smoke PRIVATE reflectcpp)
target_compile_options(reflect_smoke PRIVATE /EHsc)
