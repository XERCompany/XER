if(NOT WIN32 OR NOT TARGET XER_VideoEditor_Core)
    return()
endif()

add_executable(YTDownloader WIN32 main.cc panel.cc panel.h download.cc download.h)
target_compile_features(YTDownloader PRIVATE cxx_std_23)
target_compile_definitions(YTDownloader PRIVATE UNICODE _UNICODE NOMINMAX
    XER_YT_PREFIX_BIN="${PROJECT_SOURCE_DIR}/third_party/prefix/bin")
target_include_directories(YTDownloader PRIVATE ../video_editor ../../src/ui)
target_link_libraries(YTDownloader PRIVATE
    XER_VideoEditor_Core XER_JsonCpp XER_Cef XER_UI_Core XER_ContentOpenDialog shell32 ole32 uuid)

set_target_properties(YTDownloader PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(TARGET video_editor_cef_deploy)
    add_dependencies(YTDownloader video_editor_cef_deploy)
endif()

if(BUILD_TESTING)
    add_test(NAME XER_YTDownloader_Offline COMMAND YTDownloader --self-test)
endif()
