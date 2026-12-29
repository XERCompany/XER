add_executable(DynamicContentServer dynamic_content_server.cc)
target_include_directories(DynamicContentServer PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(DynamicContentServer PRIVATE XER_Network OpenSSL::Crypto ws2_32)

add_executable(Surround3DStudio WIN32 studio.cc scene_view.cc studio_client.cc mix.cc monitor.cc
    ../video_editor/ui2/file_dialogs.cc)
target_include_directories(Surround3DStudio PRIVATE
    "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/src/ui" ../video_editor)
target_link_libraries(Surround3DStudio PRIVATE XER_UI_Core XER_JsonCpp XER_AudioCore
    XER_ContentOpenDialog XER_Helper XER_ContentVideo XER_FFmpeg XER_Network ole32 ws2_32)
target_compile_definitions(Surround3DStudio PRIVATE UNICODE _UNICODE NOMINMAX)
target_compile_features(Surround3DStudio PRIVATE cxx_std_23)
add_dependencies(Surround3DStudio DynamicContentServer)
add_dependencies(video_editor Surround3DStudio)

if(BUILD_TESTING)
    add_test(NAME XER_Surround_UI COMMAND Surround3DStudio --self-test)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME XER_Surround_Audio
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/studio.py"
                    "$<TARGET_FILE_DIR:video_editor>")
        set_tests_properties(XER_Surround_Audio PROPERTIES TIMEOUT 150)
        add_test(NAME XER_Surround_Roundtrip
            COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/roundtrip.py"
                    "$<TARGET_FILE_DIR:video_editor>")
        set_tests_properties(XER_Surround_Roundtrip PROPERTIES
            LABELS "editor;headless" TIMEOUT 240 RUN_SERIAL TRUE)
    endif()
endif()
