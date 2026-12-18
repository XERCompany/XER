# deps sync + gn gen for the Android Skia static library.
# Required: SKIA_SRC OUT GN NDK API TARGET_CPU PREFIX.
if(NOT SKIA_SRC OR NOT OUT OR NOT GN OR NOT NDK OR NOT API OR NOT TARGET_CPU OR NOT PREFIX)
    message(FATAL_ERROR "EpSkiaAndroidGen: SKIA_SRC/OUT/GN/NDK/API/TARGET_CPU/PREFIX required")
endif()

find_program(_python3 NAMES python3 python REQUIRED)
if(NOT EXISTS "${OUT}/build.ninja")
    # This Android CPU-only build intentionally uses XER prefix libraries for
    # zlib/png/jpeg/webp/expat/freetype/harfbuzz and disables GPU/graphite.
    # None of Skia's multi-GB optional externals (emsdk, dawn, swiftshader,
    # unicodetools, icu4x, ...) are inputs to the generated ninja graph, so do
    # not waste release-runner disk/network fetching them.
    file(MAKE_DIRECTORY "${OUT}")
    set(_minimal_deps [=[deps = {
  "third_party/externals/wuffs": "https://skia.googlesource.com/external/github.com/google/wuffs-mirror-release-c.git@e3f919ccfe3ef542cfc983a82146070258fb57f8",
  "third_party/externals/zlib": "https://chromium.googlesource.com/chromium/src/third_party/zlib@646b7f569718921d7d4b5b8e22572ff6c76f2596",
}
]=])
    file(WRITE "${SKIA_SRC}/DEPS.minimal" "${_minimal_deps}")
    message(STATUS "EpSkiaAndroidGen: git-sync-deps (minimal Android dependency set) ...")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
            "GIT_SYNC_DEPS_PATH=${SKIA_SRC}/DEPS.minimal"
            "GIT_SYNC_DEPS_SKIP_EMSDK=1"
            "${_python3}" "tools/git-sync-deps"
        WORKING_DIRECTORY "${SKIA_SRC}"
        RESULT_VARIABLE _sync_rc)
    if(NOT _sync_rc EQUAL 0)
        message(FATAL_ERROR "EpSkiaAndroidGen: git-sync-deps failed (${_sync_rc})")
    endif()
endif()

# Some gn actions re-enter skia/bin/gn. Keep the exact executable beside the
# checkout instead of relying on PATH inside ninja actions.
file(MAKE_DIRECTORY "${SKIA_SRC}/bin")
execute_process(COMMAND "${CMAKE_COMMAND}" -E copy "${GN}" "${SKIA_SRC}/bin/gn")

set(_args
    "is_debug=false"
    "is_official_build=true"
    "target_os=\"android\""
    "target_cpu=\"${TARGET_CPU}\""
    "ndk=\"${NDK}\""
    "ndk_api=${API}"
    "is_component_build=false"
    "skia_use_partition_alloc=false"
    "skia_enable_graphite=false"
    "skia_enable_pdf=true"
    "skia_enable_tools=false"
    "skia_enable_skottie=true"
    "skia_enable_svg=true"
    "skia_use_expat=true"
    "skia_use_lua=false"
    "skia_use_piex=false"
    "skia_use_fontconfig=false"
    "skia_enable_fontmgr_android=false"
    "skia_enable_fontmgr_android_ndk=true"
    "skia_use_icu=false"
    "skia_use_perfetto=false"
    "skia_enable_skshaper=true"
    "skia_use_harfbuzz=true"
    "skia_use_freetype=true"
    "skia_use_system_expat=true"
    "skia_use_system_harfbuzz=true"
    "skia_use_system_libjpeg_turbo=true"
    "skia_use_system_libpng=true"
    "skia_use_system_libwebp=true"
    "skia_use_system_zlib=true"
    "skia_use_system_icu=false"
    "skia_use_system_freetype2=true"
    "skia_system_freetype2_include_path=\"${PREFIX}/include/freetype2\""
    "skia_system_freetype2_lib=\"freetype\""
    "extra_cflags=[\"-I${PREFIX}/include\",\"-I${PREFIX}/include/harfbuzz\",\"-I${PREFIX}/include/freetype2\"]"
    "extra_cflags_cc=[\"-I${PREFIX}/include\",\"-I${PREFIX}/include/harfbuzz\",\"-I${PREFIX}/include/freetype2\"]"
    "extra_ldflags=[\"-L${PREFIX}/lib\"]"
)
string(REPLACE ";" " " _args "${_args}")

message(STATUS "EpSkiaAndroidGen: gn gen ${OUT}")
execute_process(
    COMMAND "${GN}" gen "${OUT}" "--args=${_args}"
    WORKING_DIRECTORY "${SKIA_SRC}"
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "EpSkiaAndroidGen: gn gen failed (${_rc})")
endif()
