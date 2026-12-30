if(ANDROID)
    # Build android_native_app_glue from the NDK sysroot
    set(NATIVE_APP_GLUE_DIR "${ANDROID_NDK}/sources/android/native_app_glue")
    add_library(native_app_glue STATIC "${NATIVE_APP_GLUE_DIR}/android_native_app_glue.c")
    target_include_directories(native_app_glue PUBLIC "${NATIVE_APP_GLUE_DIR}")

    add_library(warlok_xr_app SHARED
        android_main.cpp
    )
    set_target_properties(warlok_xr_app PROPERTIES OUTPUT_NAME "warlok_xr")
    target_link_libraries(warlok_xr_app PRIVATE
        warlok_game
        native_app_glue
        android
        log
    )
    # Ensure ANativeActivity_onCreate is exported and not stripped by --gc-sections
    target_link_options(warlok_xr_app PRIVATE "-u" "ANativeActivity_onCreate")
else()
    add_executable(warlok_xr_desktop
        desktop_main.cpp
    )
    target_link_libraries(warlok_xr_desktop PRIVATE warlok_game)
    target_compile_definitions(warlok_xr_desktop PRIVATE
        WARLOK_REPO_ROOT="${CMAKE_SOURCE_DIR}/.."
    )
    if(WARLOK_BUILD_TESTS)
        add_test(NAME warlok_xr_handsim
            COMMAND $<TARGET_FILE:warlok_xr_desktop> --handsim
        )
    endif()
endif()
