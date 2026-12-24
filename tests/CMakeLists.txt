# Every test runs from the build root, where the dictionaries are copied.
function(inline_test name target)
    cmake_parse_arguments(T "" "" "SOURCES;LIBS" ${ARGN})
    add_executable(${target} ${T_SOURCES})
    target_link_libraries(${target} PRIVATE ${T_LIBS} GTest::gtest_main)
    add_test(NAME ${name} COMMAND ${target} WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
endfunction()

# --- Shared engine: identical on every platform ---
inline_test(Smoke.HarnessRuns  test_smoke              SOURCES unit/test_smoke.cpp)
inline_test(Tier1Test          test_tier1              SOURCES unit/test_tier1.cpp              LIBS core_lib)
target_compile_definitions(test_tier1 PRIVATE INLINE_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
inline_test(BufferGate         test_buffer_suppression SOURCES unit/test_buffer_suppression.cpp LIBS core_lib)
inline_test(WordBoundary       test_word_boundary      SOURCES unit/test_word_boundary.cpp      LIBS core_lib)
inline_test(SentenceTracker    test_sentence_tracker   SOURCES unit/test_sentence_tracker.cpp   LIBS core_lib)
inline_test(TokenValidation    test_injection_token    SOURCES unit/test_injection_token.cpp    LIBS core_lib)
inline_test(PriorityQueue      test_injection_priority SOURCES unit/test_injection_priority.cpp LIBS core_lib)
inline_test(UndoStateMachine   test_undo_state_machine SOURCES unit/test_undo_state_machine.cpp LIBS core_lib)
inline_test(ConfigPersistence  test_config_persistence SOURCES unit/test_config_persistence.cpp LIBS core_lib)
inline_test(CircuitBreaker     test_circuit_breaker    SOURCES unit/test_circuit_breaker.cpp    LIBS core_lib)
inline_test(EngineMode         test_engine_mode        SOURCES unit/test_engine_mode.cpp        LIBS core_lib)
inline_test(GhostText          test_ghost_text         SOURCES unit/test_ghost_text.cpp         LIBS core_lib)
inline_test(TextAndConfig      test_text_and_config    SOURCES unit/test_text_and_config.cpp    LIBS core_lib)

# The typing engine suite includes the fuzzer, so it is split into shards that ctest -j runs side by side.
add_executable(test_typing_engine unit/test_typing_engine.cpp)
target_link_libraries(test_typing_engine PRIVATE core_lib GTest::gtest_main)
foreach(shard RANGE 0 3)
    add_test(NAME TypingEngine.${shard} COMMAND test_typing_engine WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(TypingEngine.${shard} PROPERTIES
        ENVIRONMENT "GTEST_TOTAL_SHARDS=4;GTEST_SHARD_INDEX=${shard}")
endforeach()

# Every correction in a 30,000 line transcript must match the reference recorded from the Mac app.
add_test(NAME GoldenParity COMMAND ${CMAKE_COMMAND}
    -DGEN=$<TARGET_FILE:golden_gen> -DDICTS=${CMAKE_SOURCE_DIR}/dictionaries
    -DOUT=${CMAKE_BINARY_DIR}/golden_actual.tsv -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/golden/golden.sha256
    -P ${CMAKE_CURRENT_SOURCE_DIR}/golden/check.cmake)

if(INLINE_BUILD_GUI)
    inline_test(TrayState       test_tray_state       SOURCES unit/test_tray_state.cpp       LIBS gui_lib)
    inline_test(SettingsBinding test_settings_binding SOURCES unit/test_settings_binding.cpp LIBS gui_lib Qt6::Test)
    inline_test(HotkeyBlocklist test_hotkey_blocklist SOURCES unit/test_hotkey_blocklist.cpp LIBS gui_lib)
endif()

if(APPLE)
    inline_test(PermissionFlow        test_permission_flow         SOURCES unit/test_permission_flow.cpp         LIBS mac_platform_lib)
    inline_test(HookFilter            test_hook_filter             SOURCES unit/test_hook_filter.cpp             LIBS mac_platform_lib)
    inline_test(SecureFieldClassifier test_secure_field_classifier SOURCES unit/test_secure_field_classifier.cpp LIBS mac_platform_lib)
    inline_test(HookIntegration       hook_synth_test              SOURCES integration/mac/hook_synth_test.mm     LIBS mac_platform_lib)
    inline_test(InjectorIntegration   injector_synth_test          SOURCES integration/mac/injector_synth_test.mm LIBS mac_platform_lib)
    inline_test(MacKeyTranslation     test_mac_keys                SOURCES unit/test_mac_keys.mm                 LIBS mac_platform_lib)
    # Drives the real event tap against real windows, so it takes over the keyboard. Runs only where CI is set, and
    # needs Accessibility permission for the process that starts it.
    add_executable(live_typing integration/mac/live_typing.mm)
    target_compile_options(live_typing PRIVATE -fobjc-arc)
    target_link_libraries(live_typing PRIVATE mac_platform_lib GTest::gtest)
elseif(WIN32)
    inline_test(WinPlatformUnits test_win_platform SOURCES unit/test_win_platform.cpp LIBS win_platform_lib)
    # Drives the real keyboard hook against real windows. Needs an interactive desktop, and exclusive use of it.
    add_executable(e2e_typing integration/win/e2e_typing.cpp)
    target_link_libraries(e2e_typing PRIVATE win_platform_lib GTest::gtest)
    add_test(NAME WindowsEndToEnd COMMAND e2e_typing WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(WindowsEndToEnd PROPERTIES RUN_SERIAL TRUE TIMEOUT 240)
endif()
