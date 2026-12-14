# XER Content: MegaVisionEye (mve) — computer vision subsystem.
#
# Classical CV is hand-written (no OpenCV); AI inference rides the engine's
# onnx_session abstraction through XER_AIFindObject. Windows system libs
# cover the AES CSPRNG (bcrypt) and Media Foundation camera capture.

file(GLOB MVE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/*.cc")
file(GLOB MVE_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/*.h")

add_library(XER_ContentMve STATIC ${MVE_SOURCES} ${MVE_HEADERS})

target_include_directories(XER_ContentMve
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)

target_compile_features(XER_ContentMve PUBLIC cxx_std_23)

if(MSVC)
    target_compile_options(XER_ContentMve PRIVATE /W4 /WX- /O2)
else()
    target_compile_options(XER_ContentMve PRIVATE -Wall -Wextra -O3)
endif()

# ONNX session abstraction ships inside the find_object module in both
# build modes (YA bundle or plain static).
if(TARGET XER_AIFindObject)
    target_link_libraries(XER_ContentMve PUBLIC XER_AIFindObject)
endif()

if(WIN32)
    target_link_libraries(XER_ContentMve PUBLIC bcrypt mfplat mfreadwrite mfuuid ole32)
endif()
