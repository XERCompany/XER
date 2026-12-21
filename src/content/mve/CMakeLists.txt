# XER Content: MegaVisionEye (mve) — computer vision subsystem.
#
# Classical CV is hand-written (no OpenCV); AI inference rides the engine's
# onnx_session abstraction through XER_AIFindObject. Windows system libs
# cover the AES CSPRNG (bcrypt) and Media Foundation camera capture.

file(GLOB MVE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cc")
file(GLOB MVE_HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.h")

add_library(XER_ContentMve STATIC ${MVE_SOURCES} ${MVE_HEADERS} cuda/mve_cuda.cc)

target_include_directories(XER_ContentMve
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
if(XER_CONFIG_INCLUDE_DIR)
    target_include_directories(XER_ContentMve PUBLIC ${XER_CONFIG_INCLUDE_DIR})
endif()

target_compile_features(XER_ContentMve PUBLIC cxx_std_23)

if(MSVC)
    target_compile_options(XER_ContentMve PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/WX-;/O2>")
else()
    target_compile_options(XER_ContentMve PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-O3>")
endif()

# ONNX session abstraction ships inside the find_object module in both
# build modes (YA bundle or plain static).
if(TARGET XER_AIFindObject)
    target_link_libraries(XER_ContentMve PUBLIC XER_AIFindObject)
endif()

# Scan-to-PDF export bridges into the content layer's PdfWriter.
if(TARGET XER_ContentPdf)
    target_link_libraries(XER_ContentMve PUBLIC XER_ContentPdf)
endif()

# CUDA kernels (cuda/*.cu): same rule as src/content/ai — compiled only
# when ENABLE_CUDA is on and the CUDA language is active project-wide.
# XER_MVE_HAS_CUDA_KERNELS is defined only in that case; the runtime
# dispatch in cuda/mve_cuda.cc otherwise falls back to CPU paths.
if(ENABLE_CUDA AND CMAKE_CUDA_COMPILER_LOADED)
    file(GLOB _mve_cuda_kernel_sources "${CMAKE_CURRENT_SOURCE_DIR}/cuda/*.cu")
    target_sources(XER_ContentMve PRIVATE ${_mve_cuda_kernel_sources})
    target_compile_definitions(XER_ContentMve PUBLIC XER_MVE_HAS_CUDA_KERNELS=1)
    find_package(CUDAToolkit QUIET)
    if(CUDAToolkit_FOUND)
        target_link_libraries(XER_ContentMve PUBLIC CUDA::cudart)
    endif()
endif()

if(WIN32)
    target_link_libraries(XER_ContentMve PUBLIC bcrypt mfplat mfreadwrite mfuuid ole32)
endif()
