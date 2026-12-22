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

# Use XER's JSON reader for local GPT-2 and CLIP vocabularies. Standalone tests
# build just this source without the rest of the node graph subsystem.
if(TARGET XER_NodeGraph)
    target_link_libraries(XER_ContentMve PRIVATE XER_NodeGraph)
else()
    target_sources(XER_ContentMve PRIVATE ../../node_graph/node_graph_json.cc)
endif()

if(TARGET XER_AsyncIO)
    target_link_libraries(XER_ContentMve PRIVATE XER_AsyncIO)
else()
    # Standalone MVE uses the same worker implementation as the full runtime.
    find_package(Threads REQUIRED)
    target_sources(XER_ContentMve PRIVATE ../../async_io/io_thread_pool.cc)
    target_link_libraries(XER_ContentMve PRIVATE Threads::Threads)
endif()

# Scan-to-PDF export bridges into the content layer's PdfWriter.
if(TARGET XER_ContentPdf)
    target_link_libraries(XER_ContentMve PUBLIC XER_ContentPdf)
endif()

# CUDA image kernels do not require the ORT CUDA provider, or vice versa.
if(ENABLE_CUDA)
    if(NOT CMAKE_CUDA_COMPILER_LOADED)
        include(CheckLanguage)
        check_language(CUDA)
        if(CMAKE_CUDA_COMPILER)
            enable_language(CUDA)
        endif()
    endif()
    if(CMAKE_CUDA_COMPILER_LOADED)
        find_package(CUDAToolkit REQUIRED)
        target_sources(XER_ContentMve PRIVATE cuda/mve_kernels.cu)
        set_target_properties(XER_ContentMve PROPERTIES CUDA_STANDARD 17 CUDA_STANDARD_REQUIRED YES)
        target_compile_definitions(XER_ContentMve PUBLIC XER_MVE_HAS_CUDA_KERNELS=1)
        target_link_libraries(XER_ContentMve PUBLIC CUDA::cudart)
    else()
        message(WARNING "MVE CUDA compiler unavailable. Image operations will use the CPU.")
    endif()
endif()

if(WIN32)
    target_compile_definitions(XER_ContentMve PRIVATE NOMINMAX)
    target_link_libraries(XER_ContentMve PUBLIC bcrypt mf mfplat mfreadwrite mfuuid ole32)
endif()
