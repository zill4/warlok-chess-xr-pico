add_library(warlok_game STATIC
    telemetry.cpp
    asset_loader.cpp
    warlok_xr_game.cpp
    briefcase_screens.cpp
    duel_scene.cpp
    briefcase_case.cpp
    duel_board.cpp
    duel_cards.cpp
    duel_props.cpp
    duel_details.cpp
    duel_controls.cpp
    duel_hands.cpp
    duel_wheel.cpp
    run_screens.cpp
    play_bot.cpp
    play_bot_tracker.cpp
    tablet_carry.cpp
    case_hands.cpp
    duel_tips.cpp
    perf_probe.cpp
    duel_plates.cpp
    duel_battle.cpp
)
target_include_directories(warlok_game PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(warlok_game PUBLIC
    warlok_core
    warlok_rules
    warlok_render
    warlok_xr
    warlok_anim
    warlok_audio
    warlok_ui
    warlok_save
)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_game PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
