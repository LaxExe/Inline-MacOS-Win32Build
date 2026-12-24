add_library(win_platform_lib STATIC
    app/win_runtime.cpp
    caret/win_caret_tracker.cpp
    focus/foreground_app.cpp
    focus/uia_text.cpp
    focus/win_field_monitor.cpp
    ghost/win_ghost_overlay.cpp
    hook/key_translator.cpp
    hook/win_keyboard_hook.cpp
    hotkey/win_hotkeys.cpp
    inject/win_injector.cpp
    inject/win_text_swap.cpp
    monitor/win_input_monitor.cpp
    predict/win_predictor_client.cpp
    system/win_system.cpp
)
target_include_directories(win_platform_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)
target_link_libraries(win_platform_lib PUBLIC
    core_lib user32 gdi32 shell32 advapi32 ole32 oleaut32 uuid uiautomationcore dwmapi wtsapi32 version shlwapi
    d2d1 dwrite oleacc shcore winmm
)
