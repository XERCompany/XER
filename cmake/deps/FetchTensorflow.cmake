# Fetches the prebuilt libtensorflow C API release and stages it into the
# prefix: lib/tensorflow.lib plus the C API headers. Upstream publishes
# CPU-only builds for Windows since TF 2.11 dropped native Windows GPU support.
if(NOT EXISTS "${DEST}/libtensorflow.zip")
    file(DOWNLOAD "${URL}" "${DEST}/libtensorflow.zip" SHOW_PROGRESS STATUS st)
    list(GET st 0 rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "libtensorflow download failed: ${st}")
    endif()
endif()
file(ARCHIVE_EXTRACT INPUT "${DEST}/libtensorflow.zip" DESTINATION "${DEST}/x")
file(MAKE_DIRECTORY "${PREFIX}/bin" "${PREFIX}/lib" "${PREFIX}/include")
if(EXISTS "${DEST}/x/lib/tensorflow.lib")
    file(COPY "${DEST}/x/lib/tensorflow.lib" DESTINATION "${PREFIX}/lib")
endif()
file(GLOB dlls "${DEST}/x/lib/*.dll")
foreach(f ${dlls})
    file(COPY "${f}" DESTINATION "${PREFIX}/bin")
endforeach()
if(EXISTS "${DEST}/x/include")
    file(COPY "${DEST}/x/include/" DESTINATION "${PREFIX}/include")
endif()
# the 2.15 windows C zip is incomplete upstream: c_api.h includes headers
# the archive omits (tf_buffer.h, the whole tsl tree). The linux C tarball
# of the same release carries the complete, mutually consistent header set
# — C API headers are platform-independent, so stage include/ from there.
if(NOT EXISTS "${DEST}/libtensorflow-linux.tar.gz")
    file(DOWNLOAD
        "https://storage.googleapis.com/tensorflow/libtensorflow/libtensorflow-cpu-linux-x86_64-2.15.0.tar.gz"
        "${DEST}/libtensorflow-linux.tar.gz" SHOW_PROGRESS STATUS st)
    list(GET st 0 rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "libtensorflow linux headers download failed: ${st}")
    endif()
endif()
file(ARCHIVE_EXTRACT INPUT "${DEST}/libtensorflow-linux.tar.gz"
    DESTINATION "${DEST}/xl")
file(REMOVE_RECURSE "${PREFIX}/include/tensorflow" "${PREFIX}/include/tsl")
file(COPY "${DEST}/xl/include/tensorflow" "${DEST}/xl/include/tsl"
    DESTINATION "${PREFIX}/include")
message(STATUS "libtensorflow staged into prefix")
