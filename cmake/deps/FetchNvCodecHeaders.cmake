# nv-codec-headers — header-only NVIDIA codec API, staged into prefix/include.
if(NOT EXISTS "${DEST}/nvcodec.zip")
    file(DOWNLOAD "${URL}" "${DEST}/nvcodec.zip" SHOW_PROGRESS STATUS st)
    list(GET st 0 rc)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "nv-codec-headers download failed: ${st}")
    endif()
endif()
file(ARCHIVE_EXTRACT INPUT "${DEST}/nvcodec.zip" DESTINATION "${DEST}/x")
file(GLOB trees "${DEST}/x/nv-codec-headers-*")
list(GET trees 0 src)
file(COPY "${src}/include/ffnvcodec" DESTINATION "${PREFIX}/include")
# ffmpeg's probe is pkg-config based (ffnvcodec >= 11.0.10.3 < 11.1 branch);
# upstream generates the .pc at make-install time, synthesize it here.
if(NOT EXISTS "${PREFIX}/lib/pkgconfig")
    file(MAKE_DIRECTORY "${PREFIX}/lib/pkgconfig")
endif()
file(WRITE "${PREFIX}/lib/pkgconfig/ffnvcodec.pc"
    "prefix=${PREFIX}
"
    "includedir=\${prefix}/include
"
    "
"
    "Name: ffnvcodec
"
    "Description: FFmpeg version of Nvidia codec API headers
"
    "Version: 11.0.10.3
"
    "Cflags: -I\${includedir}
")
message(STATUS "nv-codec-headers staged into prefix")
