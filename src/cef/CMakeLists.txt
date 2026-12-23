# src/cef — XBrowser browser library, split into components:
#
#   XER_CefBase    process bootstrap: CefRuntime init/shutdown, the
#                  chrome-flags lockdown, subprocess wiring
#   XER_CefRender  page render layer: CefHost embedding (Blink output into
#                  native HWND) + the shell renderer process side
#   XER_CefMedia   media analysis: VideoScanner — frames pulled from video
#                  are scanned for QR/barcodes through the MVE vision API
#                  (the scan-to-text pipeline), toggleable at runtime
#   XER_Cef        umbrella library uniting the components with the xer-ext
#                  scheme handler and shell command surface — dependents link
#                  this one target and get the whole browser.
#
# CEF itself is provisioned by the cef EP in tools/build-deps (from-source
# chromium build into the prefix); cmake/FindCEF.cmake locates it. When
# absent, everything still compiles as inert stubs reporting unavailability.

find_package(CEF QUIET)

# ---- base component --------------------------------------------------------
add_library(XER_CefBase STATIC cef_runtime.cc cef_runtime.h)
target_include_directories(XER_CefBase PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..)

# ---- render component ------------------------------------------------------
add_library(XER_CefRender STATIC
    cef_host.cc cef_host.h
    shell_render.cc shell_render.h)
target_include_directories(XER_CefRender PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(XER_CefRender PUBLIC XER_CefBase)

# ---- media component: video-frame scanning via the MVE vision API ----------
add_library(XER_CefMedia STATIC cef_media.cc cef_media.h)
target_include_directories(XER_CefMedia PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(XER_CefMedia PUBLIC XER_CefBase XER_ContentMve)

# ---- umbrella --------------------------------------------------------------
add_library(XER_Cef STATIC
    cef_ext_scheme.cc
    shell_commands.cc
    cef_ext_scheme.h
    shell_commands.h)
target_include_directories(XER_Cef PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(XER_Cef PUBLIC XER_CefBase XER_CefRender XER_CefMedia)

if(TARGET CEF::libcef)
    foreach(component XER_CefBase XER_CefRender XER_CefMedia XER_Cef)
        target_compile_definitions(${component} PUBLIC XER_HAS_CEF=1)
    endforeach()
    target_link_libraries(XER_CefBase PUBLIC CEF::libcef CEF::libcef_dll_wrapper)
    target_link_libraries(XER_Cef PUBLIC
        XER_Flux_Core     # LogDebug logging hook
        XER_Tz            # xer-ext:// serves members from TZ archives
        XER_NetClient     # shell_commands net.* built-ins
        XER_JsonCpp)      # args/result marshaling
    message(STATUS "XER_Cef: CEF browser embedding ENABLED (${CEF_ROOT})")

    # XERBrowserShell — own CEF subprocess (replaces stock
    # bootstrap.exe): injects the `xer` src/ API object into every
    # page's V8 context; also runs standalone as a minimal browser.
    add_executable(xer_browser_shell WIN32
        xer_browser_shell.cc)
    target_link_libraries(xer_browser_shell PRIVATE
        XER_Cef
        XER_Helper       # String helpers needed by XER_Network
        XER_UI_Core)     # anime companion overlay (widgets + software raster)
    set_target_properties(xer_browser_shell PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
else()
    # Do NOT define XER_HAS_CEF here: sources test it with
    # `#if defined(XER_HAS_CEF)`, which stays true even for =0 and would
    # pull in the absent CEF headers. Leaving it undefined selects stubs.
    message(STATUS "XER_Cef: CEF not found — stub build")
endif()
