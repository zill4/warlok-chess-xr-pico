add_library(warlok_audio STATIC
    audio_engine.cpp
)
target_include_directories(warlok_audio PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(warlok_audio PUBLIC warlok_render)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_audio PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
