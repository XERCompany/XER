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

# The editor already owns XER_SQL. The standalone suite needs only the
# storage adapter. Keep the model-free mobile scanner free of SQLite.
set(_mve_prefix "${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/prefix")
if(NOT ANDROID)
    find_path(MVE_HNSW_INCLUDE hnswlib/hnswlib.h HINTS "${_mve_prefix}/include")
    if(NOT TARGET XER_SQL)
        find_path(MVE_SQLITE_INCLUDE sqlite3.h PATHS "${_mve_prefix}/include" NO_DEFAULT_PATH)
        find_library(MVE_SQLITE_LIB sqlite3 PATHS "${_mve_prefix}/lib" NO_DEFAULT_PATH)
    endif()
    if(TARGET XER_SQL OR (MVE_SQLITE_INCLUDE AND MVE_SQLITE_LIB))
        target_compile_definitions(XER_ContentMve PUBLIC XER_MVE_HAS_GALLERY=1)
        if(TARGET XER_SQL)
            target_link_libraries(XER_ContentMve PRIVATE XER_SQL)
        else()
            target_sources(XER_ContentMve PRIVATE ../../sql/storage/sqlite_database.cc)
            target_include_directories(XER_ContentMve PRIVATE "${MVE_SQLITE_INCLUDE}")
            target_link_libraries(XER_ContentMve PRIVATE "${MVE_SQLITE_LIB}")
        endif()
        if(MVE_HNSW_INCLUDE)
            target_include_directories(XER_ContentMve SYSTEM PRIVATE "${MVE_HNSW_INCLUDE}")
            target_compile_definitions(XER_ContentMve PUBLIC XER_MVE_HAS_HNSW=1)
        endif()
        set(XER_MVE_HAS_GALLERY ON PARENT_SCOPE)
    endif()
    if(XER_MVE_REQUIRE_GALLERY AND (NOT MVE_HNSW_INCLUDE OR
       (NOT TARGET XER_SQL AND NOT (MVE_SQLITE_INCLUDE AND MVE_SQLITE_LIB))))
        message(FATAL_ERROR "Build tools/build-deps/mve for SQLite and HNSW first")
    endif()
endif()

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
