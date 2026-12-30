add_executable(warlok_replay_parity
    replay_parity.cpp
)
target_link_libraries(warlok_replay_parity PRIVATE warlok_rules warlok_core)

if(WARLOK_BUILD_TESTS)
    add_test(NAME warlok_replay_golden COMMAND warlok_replay_parity --golden)
    add_test(NAME warlok_replay_crossroads COMMAND warlok_replay_parity --verify "${CMAKE_SOURCE_DIR}/tests/replays/crossroads_seed1.wreplay")
    add_test(NAME warlok_replay_twin_peaks COMMAND warlok_replay_parity --verify "${CMAKE_SOURCE_DIR}/tests/replays/twin_peaks_seed2.wreplay")
    add_test(NAME warlok_replay_gauntlet   COMMAND warlok_replay_parity --verify "${CMAKE_SOURCE_DIR}/tests/replays/gauntlet_seed3.wreplay")
endif()
