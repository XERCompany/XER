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

# --- unbundle table ---------------------------------------------------------
#   name          gn dir under third_party      gn targets            prefix lib (in lib/)         extra include subdir
# Targets are best-effort for the pinned milestone; a build failure naming a
# missing //third_party/<dir>:<target> means the shim needs that target added.
set(XER_UNBUNDLE_LIBS
    "zlib|zlib|zlib,zlib_x86_simd|zlibstatic.lib|"
    "libpng|libpng|libpng|libpng16_static.lib|"
    "libjpeg_turbo|libjpeg_turbo|libjpeg,jpeg,turbojpeg|jpeg-static.lib|"
    "libwebp|libwebp|webp,libwebp,webpdecoder,webpdemux,webpmux|libwebp.lib,libwebpdecoder.lib,libwebpdemux.lib,libwebpmux.lib|"
    "libxml|libxml|libxml,xml2|xml2.lib|libxml2"
    "brotli|brotli|brotli|brotlicommon.lib,brotlidec.lib,brotlienc.lib|"
    "freetype|freetype|freetype,freetype2|freetype.lib|freetype2"
    "harfbuzz-ng|harfbuzz-ng|harfbuzz,harfbuzz-subset|harfbuzz.lib,harfbuzz-subset.lib|harfbuzz"
)

foreach(spec ${XER_UNBUNDLE_LIBS})
    string(REPLACE "|" ";" parts "${spec}")
    list(GET parts 0 libname)
    list(GET parts 1 gndir)
    list(GET parts 2 targets)
    list(GET parts 3 libfiles)
    list(GET parts 4 incsub)
    string(TOUPPER "${libname}" LIBUP)
    string(REPLACE "-" "_" LIBUP "${LIBUP}")
    if(DEFINED XER_CHROMIUM_SYSTEM_${LIBUP} AND NOT XER_CHROMIUM_SYSTEM_${LIBUP})
        message(STATUS "[chromium] ${libname}: keeping vendored build (disabled)")
        continue()
    endif()
    set(gnfile "${src}/third_party/${gndir}/BUILD.gn")
    if(NOT EXISTS "${gnfile}")
        message(STATUS "[chromium] ${libname}: no vendored BUILD.gn — skipping")
        continue()
    endif()
    # verify every prefix lib exists before rewriting anything
    set(libs_ok TRUE)
    string(REPLACE "," ";" liblist "${libfiles}")
    string(REPLACE "," ";" targets "${targets}")
    foreach(lf ${liblist})
        if(NOT EXISTS "${prefix}/lib/${lf}")
            message(STATUS "[chromium] ${libname}: missing prefix/lib/${lf} — skipping")
            set(libs_ok FALSE)
        endif()
    endforeach()
    if(NOT libs_ok)
        continue()
    endif()
    if(NOT EXISTS "${gnfile}.xer_orig")
        file(COPY_FILE "${gnfile}" "${gnfile}.xer_orig")
    endif()
    # emit the shim
    set(shim "# XER prefix unbundle shim — original at BUILD.gn.xer_orig\n")
    set(incs "\"${prefix}/include\"")
    if(NOT incsub STREQUAL "")
        set(incs "${incs}, \"${prefix}/include/${incsub}\"")
    endif()
    string(APPEND shim "config(\"xer_prefix_config\") {\n  include_dirs = [ ${incs} ]\n}\n\n")
    string(REPLACE ";" "," tgtlist "${targets}")
    foreach(tgt ${targets})
        string(APPEND shim "source_set(\"${tgt}\") {\n  public_configs = [ \":xer_prefix_config\" ]\n  libs = [\n")
        foreach(lf ${liblist})
            string(APPEND shim "    \"${prefix}/lib/${lf}\",\n")
        endforeach()
        string(APPEND shim "  ]\n}\n\n")
    endforeach()
    file(WRITE "${gnfile}" "${shim}")
    message(STATUS "[chromium] ${libname}: unbundled -> prefix")
endforeach()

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
