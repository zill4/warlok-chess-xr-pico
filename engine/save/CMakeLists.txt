add_library(warlok_save STATIC
    save_store.cpp
)
target_include_directories(warlok_save PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(warlok_save PUBLIC warlok_render warlok_rules)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_save PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
