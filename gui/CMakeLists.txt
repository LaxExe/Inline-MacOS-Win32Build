set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

add_library(gui_lib STATIC
    tray_state.cpp
    settings_binding.cpp
    hotkey_blocklist.cpp
    settings_dialog.cpp
    permission_dialog.cpp
    main_tray_app.cpp
)
target_include_directories(gui_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_compile_definitions(gui_lib PRIVATE INLINE_VERSION="${INLINE_SHORT_VERSION}")
target_link_libraries(gui_lib PUBLIC core_lib ${INLINE_PLATFORM_LIB} Qt6::Core Qt6::Gui Qt6::Widgets)

if(APPLE)
    add_executable(Inline MACOSX_BUNDLE main.cpp)
    add_dependencies(Inline InlinePredictor)
    set_target_properties(Inline PROPERTIES
        OUTPUT_NAME "Inline"
        MACOSX_BUNDLE_BUNDLE_NAME "Inline"
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/../Info.plist
    )
    add_custom_command(TARGET Inline POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Inline>/../Resources/dictionaries"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Inline>/../Resources/models"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Inline>/../XPCServices/InlinePredictor.xpc/Contents/MacOS"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../dictionaries" "$<TARGET_FILE_DIR:Inline>/../Resources/dictionaries"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../resources/AppIcon.icns" "$<TARGET_FILE_DIR:Inline>/../Resources/AppIcon.icns"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:InlinePredictor>" "$<TARGET_FILE_DIR:Inline>/InlinePredictor"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:InlinePredictor>" "$<TARGET_FILE_DIR:Inline>/../XPCServices/InlinePredictor.xpc/Contents/MacOS/InlinePredictor"
        COMMAND ${CMAKE_COMMAND} -DMODEL_SRC=${CMAKE_CURRENT_SOURCE_DIR}/../third_party/models/smollm2-135m.gguf -DMODEL_DST=$<TARGET_FILE_DIR:Inline>/../Resources/models/smollm2-135m.gguf -P ${CMAKE_CURRENT_SOURCE_DIR}/copy_model.cmake
        COMMAND /usr/bin/codesign --force --sign - "$<TARGET_FILE_DIR:Inline>/InlinePredictor"
        COMMAND /usr/bin/codesign --force --deep --sign - -i com.inline.mac "$<TARGET_FILE_DIR:Inline>/../.."
    )
else()
    add_executable(Inline WIN32 main.cpp ${CMAKE_SOURCE_DIR}/resources/windows/inline.rc
                                         ${CMAKE_SOURCE_DIR}/resources/windows/inline.manifest)
    target_include_directories(Inline PRIVATE ${CMAKE_BINARY_DIR})
    add_custom_command(TARGET Inline POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/dictionaries" "$<TARGET_FILE_DIR:Inline>/dictionaries"
    )
    if(TARGET InlinePredictor)
        add_dependencies(Inline InlinePredictor)
        add_custom_command(TARGET Inline POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Inline>/models"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:InlinePredictor>" "$<TARGET_FILE_DIR:Inline>/InlinePredictor.exe"
            COMMAND ${CMAKE_COMMAND} -DMODEL_SRC=${CMAKE_SOURCE_DIR}/third_party/models/smollm2-135m.gguf -DMODEL_DST=$<TARGET_FILE_DIR:Inline>/models/smollm2-135m.gguf -P ${CMAKE_CURRENT_SOURCE_DIR}/copy_model.cmake
        )
    endif()
endif()
target_link_libraries(Inline PRIVATE gui_lib)

add_executable(ui_snapshot ${CMAKE_SOURCE_DIR}/tools/ui_snapshot.cpp)
target_link_libraries(ui_snapshot PRIVATE gui_lib)
