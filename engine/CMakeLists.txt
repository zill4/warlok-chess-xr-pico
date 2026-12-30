cmake_minimum_required(VERSION 3.22)
project(warlok_xr_engine LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(WARLOK_BUILD_TESTS "Build standalone engine and rules unit tests" ON)
option(WARLOK_BUILD_TOOLS "Build parity and offline asset tools" ON)
option(WARLOK_BUILD_RUNTIME "Build Vulkan + OpenXR runtime and game" ON)

if(WARLOK_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
endif()

# Locate glslc for offline GLSL -> SPIR-V compilation (shared by desktop & Android builds)
find_program(WARLOK_GLSLC
    NAMES glslc
    HINTS
        "$ENV{HOME}/Library/Android/sdk/ndk/28.2.13676358/shader-tools/darwin-x86_64"
        "$ENV{ANDROID_NDK_HOME}/shader-tools/darwin-x86_64"
        "$ENV{ANDROID_NDK_HOME}/shader-tools/linux-x86_64"
        "$ENV{ANDROID_NDK_HOME}/shader-tools/windows-x86_64"
        "${ANDROID_NDK}/shader-tools/darwin-x86_64"
        "${ANDROID_NDK}/shader-tools/linux-x86_64"
        "$ENV{VULKAN_SDK}/bin"
        /opt/homebrew/bin
)
if(WARLOK_BUILD_RUNTIME AND NOT WARLOK_GLSLC)
    message(FATAL_ERROR "glslc not found (needed for SPIR-V shaders). Check Android NDK shader-tools or Vulkan SDK.")
endif()

# Core runtime utilities (logging, typed CVars, first-class silky motion system)
add_library(warlok_core STATIC
    core/cvar.cpp
)
target_include_directories(warlok_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_subdirectory(rules)

if(WARLOK_BUILD_RUNTIME)
    add_subdirectory(third_party)
    add_subdirectory(render)
    add_subdirectory(xr)
    add_subdirectory(anim)
    add_subdirectory(audio)
    add_subdirectory(ui)
    add_subdirectory(save)
    add_subdirectory(game)
    add_subdirectory(app)
endif()

if(WARLOK_BUILD_TOOLS AND NOT ANDROID)
    add_subdirectory(tools/replay_parity)
endif()
