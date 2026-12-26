include(${CMAKE_CURRENT_LIST_DIR}/EpCleanPath.cmake)
# chromium patch phase: substitute chromium vendored third_party libraries
# with the XER prefix builds, then run gclient hooks (llvm-build, hermetic
# msvc/sdk cipd packages, node, ...) which need the synced tree in place.
#
# Unbundle mechanism: for each enabled library the vendored BUILD.gn is
# backed up to BUILD.gn.xer_orig and replaced with a source_set shim that
# keeps the upstream target names but forwards include paths and the import
# to the prefix .lib. Dependent chromium targets therefore link the prefix
# build with zero changes to chromium code. XER_CHROMIUM_SYSTEM_<LIB>=OFF
# (cache or -D) keeps the vendored build for any library that turns out to
# depend on chromium-patched internals.
#
# Expected -D vars: WORK, PREFIX
#
# Resume contract: shim application is idempotent (backup taken once);
# gclient runhooks is re-entrant and skips already-provisioned packages.

if(NOT DEFINED WORK OR NOT DEFINED PREFIX)
    message(FATAL_ERROR "EpChromiumPatch: WORK and PREFIX required")
endif()

set(src "${WORK}/chromium/src")
set(dt "${WORK}/depot_tools")
file(TO_CMAKE_PATH "${PREFIX}" prefix)
file(TO_CMAKE_PATH "${dt}" dt_path)
if(CMAKE_HOST_WIN32)
    set(ENV{PATH} "${dt_path};$ENV{PATH}")
else()
    set(ENV{PATH} "${dt_path}:$ENV{PATH}")
endif()
set(ENV{DEPOT_TOOLS_WIN_TOOLCHAIN} "0")
set(ENV{DEPOT_TOOLS_UPDATE} "0")
set(ENV{CHROME_HEADLESS} "1")
if(CMAKE_HOST_WIN32)
    set(gclient_cmd "${dt}/gclient.bat")
else()
    set(gclient_cmd "${dt}/gclient")
endif()

# --- unbundle shims ---------------------------------------------------------
# Per-library shim templates live in cmake/deps/chromium_shims/<dir>_BUILD.gn.in
# and mirror the structure of chromium's own //build/linux/unbundle/*.gn files
# (exact upstream target names, configs and compiled chromium wrapper sources)
# with pkg-config substituted by direct prefix paths. Templates use @XER_PREFIX@
# substituted below. XER_CHROMIUM_SYSTEM_<LIB>=OFF keeps the vendored build.
set(XER_UNBUNDLE_DIRS
    zlib
    libpng
    libjpeg_turbo
    libwebp
    libxml
    brotli
    freetype
    harfbuzz-ng
)

set(shim_dir "${CMAKE_CURRENT_LIST_DIR}/chromium_shims")
foreach(gndir ${XER_UNBUNDLE_DIRS})
    string(TOUPPER "${gndir}" LIBUP)
    string(REPLACE "-" "_" LIBUP "${LIBUP}")
    if(DEFINED XER_CHROMIUM_SYSTEM_${LIBUP} AND NOT XER_CHROMIUM_SYSTEM_${LIBUP})
        message(STATUS "[chromium] ${gndir}: keeping vendored build (disabled)")
        continue()
    endif()
    set(gnfile "${src}/third_party/${gndir}/BUILD.gn")
    set(template "${shim_dir}/${gndir}_BUILD.gn.in")
    if(NOT EXISTS "${gnfile}")
        message(STATUS "[chromium] ${gndir}: no vendored BUILD.gn — skipping")
        continue()
    endif()
    if(NOT EXISTS "${template}")
        message(STATUS "[chromium] ${gndir}: no shim template — skipping")
        continue()
    endif()
    if(NOT EXISTS "${gnfile}.xer_orig")
        file(COPY_FILE "${gnfile}" "${gnfile}.xer_orig")
    endif()
    set(XER_PREFIX "${prefix}")
    configure_file("${template}" "${gnfile}" @ONLY)
    message(STATUS "[chromium] ${gndir}: unbundled -> prefix")
endforeach()

# ffmpeg is opt-in, inverted default: static prefix archives cannot dedupe
# against a static chromium link anyway, and the chromium fork carries
# patches a vanilla build lacks. Enable explicitly with
# -DXER_CHROMIUM_SYSTEM_FFMPEG=ON to experiment.
if(XER_CHROMIUM_SYSTEM_FFMPEG)
    set(gnfile "${src}/third_party/ffmpeg/BUILD.gn")
    set(template "${shim_dir}/ffmpeg_BUILD.gn.in")
    if(EXISTS "${gnfile}" AND EXISTS "${template}")
        if(NOT EXISTS "${gnfile}.xer_orig")
            file(COPY_FILE "${gnfile}" "${gnfile}.xer_orig")
        endif()
        set(XER_PREFIX "${prefix}")
        configure_file("${template}" "${gnfile}" @ONLY)
        message(STATUS "[chromium] ffmpeg: unbundled -> prefix (opt-in)")
    endif()
else()
    message(STATUS "[chromium] ffmpeg: vendored build (default — opt in via XER_CHROMIUM_SYSTEM_FFMPEG=ON)")
endif()

# --- gclient runhooks --------------------------------------------------------
if(NOT EXISTS "${WORK}/chromium/.xer_hooks_done")
    message(STATUS "[chromium] gclient runhooks (llvm-build + hermetic toolchain)")
    execute_process(
        COMMAND "${gclient_cmd}" runhooks
        WORKING_DIRECTORY "${WORK}/chromium"
        RESULT_VARIABLE rc
        OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        file(WRITE "${WORK}/chromium/.xer_hooks_last_error" "${out}\n${err}")
        message(FATAL_ERROR "gclient runhooks failed: ${rc} — see .xer_hooks_last_error")
    endif()
    file(WRITE "${WORK}/chromium/.xer_hooks_done" "done")
endif()

message(STATUS "[chromium] patch phase complete")
