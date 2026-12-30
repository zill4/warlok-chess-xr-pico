add_library(warlok_xr STATIC
    hand_filter.cpp
    desktop_xr_session.cpp
    openxr_session.cpp
)
target_include_directories(warlok_xr PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(warlok_xr PUBLIC warlok_render)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_xr PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-unused-private-field)
endif()
if(WARLOK_BUILD_TESTS AND NOT ANDROID)
    add_executable(warlok_xr_seat_tests seat_test.cpp)
    target_link_libraries(warlok_xr_seat_tests PRIVATE warlok_xr)
    add_test(NAME warlok_xr_seat COMMAND warlok_xr_seat_tests)
    add_executable(warlok_xr_hand_filter_tests hand_filter_test.cpp)
    target_link_libraries(warlok_xr_hand_filter_tests PRIVATE warlok_xr)
    add_test(NAME warlok_xr_hand_filter COMMAND warlok_xr_hand_filter_tests)
    add_executable(warlok_xr_pico_hand_model_tests pico_hand_model_test.cpp)
    target_link_libraries(warlok_xr_pico_hand_model_tests PRIVATE warlok_xr)
    add_test(NAME warlok_xr_pico_hand_model COMMAND warlok_xr_pico_hand_model_tests)
endif()
