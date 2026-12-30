set(WARLOK_SHADERS
    pbr_scene.vert
    pbr_scene.frag
    shadow.vert
    shadow.frag
    ghost_hand.vert
    ghost_hand.frag
    fx_quad.vert
    fx_quad.frag
    lib_scene.vert
    lib_scene.frag
    overdraw.frag
)

set(WARLOK_SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/spv")
file(MAKE_DIRECTORY "${WARLOK_SPV_DIR}")

# A source compiled a second time with a define, under another name: "source|name|define". WARLOK_DISCARD keeps the
# discard of the masked library materials and of the PBR alpha cut-out; the plain build of each has none, so its depth test
# can run before the shader (docs/XR_PORT_AUDIT.md E1).
set(WARLOK_SHADER_VARIANTS
    "lib_scene.frag|lib_scene_masked.frag|-DWARLOK_DISCARD"
    "pbr_scene.frag|pbr_scene_cutout.frag|-DWARLOK_DISCARD"
)
# The library shader once a material family, -DWARLOK_FAMILY=n: each module carries its family's code alone, every other
# family's folded away, for the pipelines Renderer::start_family_pipelines makes (warlok.R.TileGpu bit 16). Default,
# Translucent and Fx (0, 12, 13) run Tile3D's path and use its module (lib_scene_f1). Keep in step with kLibFamilySpv in
# renderer.cpp.
foreach(F 1 2 3 4 5 6 7 8 9 10 11 14 15 16 17 18 19 20 21 22 23 24 25)
    list(APPEND WARLOK_SHADER_VARIANTS "lib_scene.frag|lib_scene_f${F}.frag|-DWARLOK_FAMILY=${F}")
endforeach()

# The SPIR-V goes through glslc's optimiser (E6), for the desktop and the Android build alike. -DWARLOK_GLSLC_FLAGS= turns
# it off.
set(WARLOK_GLSLC_FLAGS "-O" CACHE STRING "Extra glslc flags for every shader")
separate_arguments(WARLOK_GLSLC_FLAG_LIST NATIVE_COMMAND "${WARLOK_GLSLC_FLAGS}")

set(WARLOK_SPV_FILES "")
function(warlok_compile_shader SRC_NAME OUT_NAME)
    set(SRC "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SRC_NAME}")
    set(OUT "${WARLOK_SPV_DIR}/${OUT_NAME}.spv")
    add_custom_command(
        OUTPUT "${OUT}"
        COMMAND "${WARLOK_GLSLC}" --target-env=vulkan1.1 ${WARLOK_GLSLC_FLAG_LIST} ${ARGN} -I "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${SRC}" -o "${OUT}"
        DEPENDS "${SRC}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/common.glsl"
        COMMENT "Compiling GLSL -> SPIR-V: ${OUT_NAME}"
        VERBATIM
    )
    list(APPEND WARLOK_SPV_FILES "${OUT}")
    set(WARLOK_SPV_FILES "${WARLOK_SPV_FILES}" PARENT_SCOPE)
endfunction()
foreach(SH ${WARLOK_SHADERS})
    warlok_compile_shader("${SH}" "${SH}")
endforeach()
foreach(V ${WARLOK_SHADER_VARIANTS})
    string(REPLACE "|" ";" V_PARTS "${V}")
    list(GET V_PARTS 0 V_SRC)
    list(GET V_PARTS 1 V_NAME)
    list(GET V_PARTS 2 V_DEFINE)
    warlok_compile_shader("${V_SRC}" "${V_NAME}" "${V_DEFINE}")
endforeach()

set(WARLOK_EMBED_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/warlok_embedded_shaders.h")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(
    OUTPUT "${WARLOK_EMBED_HEADER}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/embed_spv.py" "${WARLOK_EMBED_HEADER}" ${WARLOK_SPV_FILES}
    DEPENDS "${CMAKE_SOURCE_DIR}/tools/embed_spv.py" ${WARLOK_SPV_FILES}
    COMMENT "Embedding compiled SPIR-V shaders into warlok_embedded_shaders.h"
    VERBATIM
)

add_library(warlok_render STATIC
    asset_io.cpp
    vk_context.cpp
    texture.cpp
    mesh.cpp
    renderer.cpp
    material_library.cpp
    "${WARLOK_EMBED_HEADER}"
)
target_include_directories(warlok_render PUBLIC
    ${CMAKE_SOURCE_DIR}
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
)
target_link_libraries(warlok_render PUBLIC
    warlok_core
    warlok_third_party
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_render PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
