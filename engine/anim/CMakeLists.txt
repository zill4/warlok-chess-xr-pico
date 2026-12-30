add_library(warlok_anim STATIC
    figure_animator.cpp
)
target_include_directories(warlok_anim PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(warlok_anim PUBLIC warlok_render)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_anim PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
