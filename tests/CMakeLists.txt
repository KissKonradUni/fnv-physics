cmake_minimum_required(VERSION 3.25)
# Native unit tests (host compiler) of the platform-independent parts of the plugin.
project(fnv_physics_tests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
add_compile_options(-Wall -Wextra -Werror -fsanitize=address,undefined)
add_link_options(-fsanitize=address,undefined)

add_executable(sm3_test sm3_test.cpp ${ROOT}/src/sm3.cpp)
target_include_directories(sm3_test PRIVATE ${ROOT})

add_executable(physics_test physics_test.cpp ${ROOT}/src/softbody.cpp)
target_include_directories(physics_test PRIVATE ${ROOT})

add_executable(patch_test patch_test.cpp ${ROOT}/src/patch.cpp ${ROOT}/src/sm3.cpp
               ${ROOT}/src/softbody.cpp)
target_include_directories(patch_test PRIVATE ${ROOT})

# reflect-cpp (with its bundled yyjson) for the config round trip, built without sanitizers
set(REFLECTCPP_JSON ON CACHE BOOL "" FORCE)
set(REFLECTCPP_USE_BUNDLED_DEPENDENCIES ON CACHE BOOL "" FORCE)
set(REFLECTCPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(REFLECTCPP_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(REFLECTCPP_USE_VCPKG OFF CACHE BOOL "" FORCE)
add_subdirectory(${ROOT}/external/reflect-cpp ${CMAKE_BINARY_DIR}/reflect-cpp EXCLUDE_FROM_ALL)
target_compile_options(reflectcpp PRIVATE -w)
add_executable(config_test config_test.cpp ${ROOT}/src/config.cpp ${ROOT}/src/profile_defaults.cpp
               ${ROOT}/src/profile_edit.cpp ${ROOT}/src/hotkey.cpp)
target_include_directories(config_test PRIVATE ${ROOT})
target_link_libraries(config_test PRIVATE reflectcpp)
