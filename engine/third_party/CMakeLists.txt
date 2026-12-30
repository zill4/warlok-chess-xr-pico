include(FetchContent)
set(FETCHCONTENT_BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/_downloads" CACHE PATH "" FORCE)

# --- Vulkan headers + volk ---
add_library(warlok_volk STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/volk/volk.c
)
target_include_directories(warlok_volk PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/volk
)
target_compile_definitions(warlok_volk PUBLIC VK_NO_PROTOTYPES)

if(ANDROID)
    target_compile_definitions(warlok_volk PUBLIC VK_USE_PLATFORM_ANDROID_KHR)
    # NDK sysroot provides <vulkan/vulkan.h>
elseif(APPLE)
    target_compile_definitions(warlok_volk PUBLIC
        VK_USE_PLATFORM_METAL_EXT
        VK_USE_PLATFORM_MACOS_MVK
    )
    find_path(VULKAN_INCLUDE_DIR vulkan/vulkan.h
        HINTS /opt/homebrew/include /usr/local/include ENV VULKAN_SDK
        PATH_SUFFIXES include
    )
    if(VULKAN_INCLUDE_DIR)
        target_include_directories(warlok_volk PUBLIC ${VULKAN_INCLUDE_DIR})
    else()
        find_package(Vulkan REQUIRED)
        target_include_directories(warlok_volk PUBLIC ${Vulkan_INCLUDE_DIRS})
    endif()
else()
    find_package(Vulkan REQUIRED)
    target_include_directories(warlok_volk PUBLIC ${Vulkan_INCLUDE_DIRS})
endif()

# --- Header-only + single-TU bundled third-party deps (VMA, cgltf, stb, miniaudio, nlohmann/json) ---
add_library(warlok_third_party STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party_impl.cpp
)
target_include_directories(warlok_third_party PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/vma
    ${CMAKE_CURRENT_SOURCE_DIR}/cgltf
    ${CMAKE_CURRENT_SOURCE_DIR}/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/miniaudio
    ${CMAKE_CURRENT_SOURCE_DIR}/nlohmann
    ${CMAKE_CURRENT_SOURCE_DIR}/openxr
)
target_link_libraries(warlok_third_party PUBLIC warlok_volk)
if(ANDROID)
    target_link_libraries(warlok_third_party PUBLIC dl log android aaudio)
elseif(APPLE)
    target_link_libraries(warlok_third_party PUBLIC
        "-framework CoreAudio"
        "-framework AudioToolbox"
        "-framework CoreFoundation"
        dl pthread
    )
elseif(UNIX)
    target_link_libraries(warlok_third_party PUBLIC dl pthread m)
endif()

# --- GLM ---
if(NOT ANDROID)
    find_package(glm CONFIG QUIET)
endif()
if(NOT TARGET glm::glm)
    FetchContent_Declare(
        glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG 1.0.1
        GIT_SHALLOW TRUE
    )
    set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(glm)
endif()
target_link_libraries(warlok_third_party PUBLIC glm::glm)

# --- FreeType ---
if(NOT ANDROID)
    find_package(Freetype QUIET)
endif()
if(TARGET Freetype::Freetype)
    target_link_libraries(warlok_third_party PUBLIC Freetype::Freetype)
else()
    set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        freetype
        GIT_REPOSITORY https://github.com/freetype/freetype.git
        GIT_TAG VER-2-13-3
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(freetype)
    target_link_libraries(warlok_third_party PUBLIC freetype)
endif()

# --- Ogg + Opus + Opusfile (streaming 48 kHz music) ---
if(NOT ANDROID)
    find_path(OPUSFILE_INCLUDE_DIR opus/opusfile.h HINTS /opt/homebrew/include /usr/local/include)
    find_library(OPUSFILE_LIB opusfile HINTS /opt/homebrew/lib /usr/local/lib)
    find_library(OPUS_LIB opus HINTS /opt/homebrew/lib /usr/local/lib)
    find_library(OGG_LIB ogg HINTS /opt/homebrew/lib /usr/local/lib)
endif()

if(OPUSFILE_INCLUDE_DIR AND OPUSFILE_LIB AND OPUS_LIB AND OGG_LIB)
    add_library(warlok_opusfile INTERFACE)
    target_include_directories(warlok_opusfile INTERFACE
        ${OPUSFILE_INCLUDE_DIR}
        ${OPUSFILE_INCLUDE_DIR}/opus
    )
    target_link_libraries(warlok_opusfile INTERFACE ${OPUSFILE_LIB} ${OPUS_LIB} ${OGG_LIB})
    target_link_libraries(warlok_third_party PUBLIC warlok_opusfile)
else()
    set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
    set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        ogg
        GIT_REPOSITORY https://github.com/xiph/ogg.git
        GIT_TAG v1.3.5
        GIT_SHALLOW TRUE
    )
    set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
    set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        opus
        GIT_REPOSITORY https://github.com/xiph/opus.git
        GIT_TAG v1.5.2
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(
        opusfile
        GIT_REPOSITORY https://github.com/xiph/opusfile.git
        GIT_TAG v0.12
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(ogg opus)
    FetchContent_GetProperties(opusfile)
    if(NOT opusfile_POPULATED)
        FetchContent_Populate(opusfile)
    endif()
    add_library(warlok_opusfile STATIC
        ${opusfile_SOURCE_DIR}/src/info.c
        ${opusfile_SOURCE_DIR}/src/internal.c
        ${opusfile_SOURCE_DIR}/src/opusfile.c
        ${opusfile_SOURCE_DIR}/src/stream.c
    )
    target_include_directories(warlok_opusfile PUBLIC
        ${opusfile_SOURCE_DIR}/include
        ${opus_SOURCE_DIR}/include
        ${ogg_SOURCE_DIR}/include
        ${ogg_BINARY_DIR}/include
    )
    target_link_libraries(warlok_opusfile PUBLIC opus ogg)
    target_link_libraries(warlok_third_party PUBLIC warlok_opusfile)
endif()

# --- OpenXR loader (PICO OpenXR SDK 6.0.0 for pico flavor; Khronos Prefab AAR for galaxyxr/universal) & SDL3 (Desktop) ---
option(WARLOK_USE_PICO_OPENXR_LOADER "Link PICO official OpenXR SDK 6.0.0 loader instead of Khronos Prefab" OFF)
if(ANDROID)
    if(WARLOK_USE_PICO_OPENXR_LOADER)
        set(PICO_OPENXR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/pico_openxr")
        set(PICO_OPENXR_LIB "${PICO_OPENXR_DIR}/libs/${ANDROID_ABI}/libopenxr_loader.so")
        if(NOT EXISTS "${PICO_OPENXR_LIB}")
            message(FATAL_ERROR "PICO OpenXR SDK loader missing: ${PICO_OPENXR_LIB}")
        endif()
        add_library(PICO::openxr_loader SHARED IMPORTED)
        set_target_properties(PICO::openxr_loader PROPERTIES
            IMPORTED_LOCATION "${PICO_OPENXR_LIB}"
            INTERFACE_INCLUDE_DIRECTORIES "${PICO_OPENXR_DIR}/include"
        )
        target_include_directories(warlok_third_party BEFORE PUBLIC "${PICO_OPENXR_DIR}/include")
        target_link_libraries(warlok_third_party PUBLIC PICO::openxr_loader)
        target_compile_definitions(warlok_third_party PUBLIC WARLOK_PICO_OPENXR_SDK=1)
        message(STATUS "Warlok XR: linking PICO OpenXR SDK 6.0.0 loader (${PICO_OPENXR_LIB})")
    else()
        find_package(OpenXR REQUIRED CONFIG)
        target_link_libraries(warlok_third_party PUBLIC OpenXR::openxr_loader)
    endif()
    target_compile_definitions(warlok_third_party PUBLIC
        XR_USE_PLATFORM_ANDROID
        XR_USE_GRAPHICS_API_VULKAN
        WARLOK_PLATFORM_ANDROID=1
    )
else()
    find_package(SDL3 CONFIG REQUIRED)
    target_link_libraries(warlok_third_party PUBLIC SDL3::SDL3)
    target_compile_definitions(warlok_third_party PUBLIC
        XR_USE_GRAPHICS_API_VULKAN
        WARLOK_PLATFORM_DESKTOP=1
    )
endif()
