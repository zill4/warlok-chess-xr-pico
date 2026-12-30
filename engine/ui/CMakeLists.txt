add_library(warlok_ui STATIC
    loc.cpp
    ui_canvas.cpp
    page_painter.cpp
    card_face.cpp
)
target_include_directories(warlok_ui PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(warlok_ui PUBLIC warlok_render warlok_rules)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_ui PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
