set(WARLOK_REPO_ROOT "${CMAKE_SOURCE_DIR}/..")
set(WARLOK_UE_RULES_DIR "${WARLOK_REPO_ROOT}/Source/WarlokChess/Rules")
set(WARLOK_UE_GAME_DIR  "${WARLOK_REPO_ROOT}/Source/WarlokChess")

# Compile the exact production rules core from Source/WarlokChess/Rules/ unmodified.
# Zero changes to Source/; single source of truth shared with Unreal.
add_library(warlok_rules STATIC
    "${WARLOK_UE_RULES_DIR}/WarlokRulesCore.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokRulesAI.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokMonsterDecks.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokRun.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokPlays.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokRails.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokRunSave.cpp"
    "${WARLOK_UE_RULES_DIR}/WarlokArtMap.cpp"
    rules_cvars.cpp
)

target_include_directories(warlok_rules PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/shim"
    "${WARLOK_UE_RULES_DIR}"
    "${WARLOK_UE_GAME_DIR}"
)
target_link_libraries(warlok_rules PUBLIC warlok_core)
target_compile_definitions(warlok_rules PUBLIC
    WARLOK_REPO_ROOT="${WARLOK_REPO_ROOT}"
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(warlok_rules PRIVATE -Wno-unused-function -Wno-unused-parameter -Wno-shadow)
endif()

if(WARLOK_BUILD_TESTS)
    # All 142 tests in Rules/ covering today's ruleset (including Golden 0xb37ea882, Drift, Rails,
    # MonsterDecks, PhaseF, Playtest4/5, FlipEffects, Elements, Run, RunSave) + 2 WarlokTips tests
    # + engine/core motion & Unreal binary save compatibility tests.
    # Compile Source/WarlokChess/WarlokTips.cpp directly with RunWidget.h redirected to the test stub
    # (same-dir quote lookup would otherwise pull in Unreal's Blueprint/UserWidget.h).
    file(READ "${WARLOK_UE_GAME_DIR}/WarlokTips.cpp" _WARLOK_TIPS_SRC)
    string(REPLACE "#include \"RunWidget.h\"" "#include \"RunWidgetStub.h\"" _WARLOK_TIPS_SRC "${_WARLOK_TIPS_SRC}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/WarlokTips_test.cpp" "${_WARLOK_TIPS_SRC}")

    add_executable(warlok_rules_tests
        warlok_rules_test_main.cpp
        motion_tests.cpp
        "${WARLOK_UE_RULES_DIR}/WarlokRulesCoreTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokPhaseFTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRunTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokPlaytest4Tests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokPlaytest5Tests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokFlipEffectsTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokMonsterDecksTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokElementTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRailsTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRunSaveTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRuleDriftTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRunV2CoreTests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRulesV2Tests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRunV2AITests.cpp"
        "${WARLOK_UE_RULES_DIR}/WarlokRunV2Tests.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/WarlokTips_test.cpp"
    )
    target_include_directories(warlok_rules_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/shim/test_stubs"
    )
    target_compile_definitions(warlok_rules_tests PRIVATE WITH_DEV_AUTOMATION_TESTS=1)
    target_link_libraries(warlok_rules_tests PRIVATE warlok_rules warlok_core)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(warlok_rules_tests PRIVATE -Wno-unused-function -Wno-unused-parameter -Wno-shadow)
    endif()

    add_test(NAME warlok_rules_all COMMAND warlok_rules_tests)
endif()
