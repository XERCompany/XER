# tests/cef — XBrowser component tests. The scanner suite is headless:
# it exercises frame ingestion + MVE vision scanning without a running
# Chromium, so it runs in every tree regardless of the cef EP's progress.
if(NOT TARGET XER_CefMedia)
    return()
endif()

add_executable(XER_Cef_Tests video_scanner_tests.cc)
target_link_libraries(XER_Cef_Tests PRIVATE XER_CefMedia XER_ContentMve)
add_test(NAME XER_Cef_VideoScanner COMMAND XER_Cef_Tests)
