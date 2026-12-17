# Applies the XER ServerAudio bridge (libavxersocket + af_xersocket +
# -xer-* ff tool options) to an ffmpeg source tree.
#
#   cmake -DSRC=<ffmpeg checkout>
#         -DPATCH_DIR=<repo>/tools/build-deps/ffmpeg-xersocket
#         -P EpFfmpegXerSocket.cmake
#
# Every edit is anchored on unique upstream text; a missing anchor aborts
# the patch so upstream drift is caught instead of silently skipped.

if(NOT SRC OR NOT EXISTS "${SRC}/configure")
    message(FATAL_ERROR "EpFfmpegXerSocket: SRC='${SRC}' is not an ffmpeg checkout")
endif()
if(NOT PATCH_DIR OR NOT EXISTS "${PATCH_DIR}/libavxersocket/xersocket.h")
    message(FATAL_ERROR "EpFfmpegXerSocket: PATCH_DIR='${PATCH_DIR}' missing")
endif()

# --- helper: literal string replace with existence check -------------------
function(xs_edit relpath match replace)
    set(_f "${SRC}/${relpath}")
    file(READ "${_f}" _c)
    # idempotency: check the REPLACED text first — anchors that are
    # substrings of their replacement still match after patching and
    # would otherwise be applied twice (patch step re-runs freely)
    string(FIND "${_c}" "${replace}" _rpos)
    if(NOT _rpos EQUAL -1)
        message(STATUS "already patched ${relpath}")
        return()
    endif()
    string(FIND "${_c}" "${match}" _pos)
    if(_pos EQUAL -1)
        message(FATAL_ERROR "EpFfmpegXerSocket: anchor not found in ${relpath}: ${match}")
    endif()
    string(REPLACE "${match}" "${replace}" _c "${_c}")
    file(WRITE "${_f}" "${_c}")
    message(STATUS "patched ${relpath}")
endfunction()

# --- copy the new sources ---------------------------------------------------
file(COPY "${PATCH_DIR}/libavxersocket" DESTINATION "${SRC}")
file(COPY "${PATCH_DIR}/libavfilter/af_xersocket.c" DESTINATION "${SRC}/libavfilter")
# FFmpeg's top-level Makefile includes <library>/Makefile for every enabled
# library. Keep this generated here instead of in the patch tree because the
# repository-wide .gitignore ignores bare Makefile paths.
file(WRITE "${SRC}/libavxersocket/Makefile" [==[NAME = avxersocket
DESC = XER ServerAudio bridge library
FFLIBS = avutil

HEADERS = xersocket.h \
          version.h \
          version_major.h \

OBJS = xersocket.o \
       version.o
]==])

# --- configure: register the library + wire the filter dep ------------------
xs_edit("configure" "    swresample\n    avutil\n\"\n\nLICENSE_LIST"
        "    swresample\n    avxersocket\n    avutil\n\"\n\nLICENSE_LIST")
xs_edit("configure" "swresample_deps=\"avutil\""
        "swresample_deps=\"avutil\"\navxersocket_deps=\"avutil\"")
xs_edit("configure" "avfilter_extralibs=\"pthreads_extralibs\""
        "avfilter_extralibs=\"pthreads_extralibs\"\navxersocket_extralibs=\"network_extralibs\"")
xs_edit("configure" "extralibs_swresample=\"$swresample_extralibs\""
        "extralibs_swresample=\"$swresample_extralibs\"\nextralibs_avxersocket=\"$avxersocket_extralibs\"")
xs_edit("configure" "enabled aresample_filter    && prepend avfilter_deps \"swresample\""
        "enabled aresample_filter    && prepend avfilter_deps \"swresample\"\nenabled xersocket_filter    && prepend avfilter_deps \"avxersocket\"")

# --- top Makefile: lib list --------------------------------------------------
xs_edit("Makefile" "ALLFFLIBS = avcodec avdevice avfilter avformat avutil postproc swscale swresample"
        "ALLFFLIBS = avcodec avdevice avfilter avformat avutil postproc swscale swresample avxersocket")
xs_edit("Makefile" "FFLIBS-$(CONFIG_SWSCALE)    += swscale"
        "FFLIBS-$(CONFIG_SWSCALE)    += swscale\nFFLIBS-$(CONFIG_AVXERSOCKET) += avxersocket")

# --- libavfilter: register the filter ---------------------------------------
xs_edit("libavfilter/Makefile" "OBJS-$(CONFIG_AAP_FILTER)                    += af_aap.o"
        "OBJS-$(CONFIG_AAP_FILTER)                    += af_aap.o\nOBJS-$(CONFIG_XERSOCKET_FILTER)               += af_xersocket.o")
xs_edit("libavfilter/allfilters.c" "extern const AVFilter ff_af_aap;"
        "extern const AVFilter ff_af_aap;\nextern const AVFilter ff_af_xersocket;")

# --- fftools/ffmpeg_opt.c: globals + options ---------------------------------
xs_edit("fftools/ffmpeg_opt.c" "#define OFFSET(x) offsetof(OptionsContext, x)"
        "#define OFFSET(x) offsetof(OptionsContext, x)\n\nconst char *xer_connect = NULL;\nconst char *xer_fx_apply = NULL;\nint xer_postprocess = 0;\nint xer_analyze = 0;")
xs_edit("fftools/ffmpeg_opt.c"
        "    { \"af\",               OPT_TYPE_FUNC,    OPT_AUDIO | OPT_FUNC_ARG  | OPT_PERFILE | OPT_OUTPUT | OPT_HAS_CANON,\n        { .func_arg = opt_audio_filters },\n        \"alias for -filter:a (apply filters to audio streams)\", \"filter_graph\",\n        .u1.name_canon = \"filter\", },"
        "    { \"af\",               OPT_TYPE_FUNC,    OPT_AUDIO | OPT_FUNC_ARG  | OPT_PERFILE | OPT_OUTPUT | OPT_HAS_CANON,\n        { .func_arg = opt_audio_filters },\n        \"alias for -filter:a (apply filters to audio streams)\", \"filter_graph\",\n        .u1.name_canon = \"filter\", },\n    { \"xer-connect\",     OPT_TYPE_STRING, OPT_AUDIO | OPT_OUTPUT | OPT_EXPERT,\n        { &xer_connect }, \"ServerAudio endpoint\", \"host:port\" },\n    { \"xer-fx-apply\",    OPT_TYPE_STRING, OPT_AUDIO | OPT_OUTPUT | OPT_EXPERT,\n        { &xer_fx_apply }, \"ServerAudio effect(s) to apply\", \"effect[,effect...]\" },\n    { \"xer-postprocess\", OPT_TYPE_BOOL,   OPT_AUDIO | OPT_OUTPUT | OPT_EXPERT,\n        { &xer_postprocess }, \"ServerAudio postprocess pass\" },\n    { \"xer-analyzer\",    OPT_TYPE_BOOL,   OPT_AUDIO | OPT_OUTPUT | OPT_EXPERT,\n        { &xer_analyze }, \"ServerAudio analyzer report\" },")

# --- fftools/ffmpeg.h: extern declarations -----------------------------------
xs_edit("fftools/ffmpeg.h" "int fg_create(FilterGraph **pfg, char *graph_desc, Scheduler *sch);"
        "int fg_create(FilterGraph **pfg, char *graph_desc, Scheduler *sch);\n\nextern const char *xer_connect;\nextern const char *xer_fx_apply;\nextern int xer_postprocess;\nextern int xer_analyze;")

# --- fftools/ffmpeg_mux_init.c: inject xersocket into audio graphs ----------
# NOTE: the replacement must be ONE string — extra arguments to xs_edit are
# silently ignored (this bug previously truncated the function body).
xs_edit("fftools/ffmpeg_mux_init.c"
        "    return *dst ? 0 : AVERROR(ENOMEM);\n}\n\nstatic int parse_matrix_coeffs"
        "    if (ost->type == AVMEDIA_TYPE_AUDIO && xer_connect && *xer_connect) {\n        const char *colon = strrchr(xer_connect, ':');\n        char host[128] = \"127.0.0.1\";\n        int port = 7450;\n        char *xer;\n        if (colon) {\n            snprintf(host, sizeof(host), \"%.*s\", (int)(colon - xer_connect), xer_connect);\n            port = atoi(colon + 1);\n        } else {\n            snprintf(host, sizeof(host), \"%s\", xer_connect);\n        }\n        xer = av_asprintf(\"%s,xersocket=host=%s:port=%d%s%s%s%s%s\",\n                                *dst ? *dst : \"anull\", host, port,\n                                xer_fx_apply && *xer_fx_apply ? \":fx='\" : \"\",\n                                xer_fx_apply && *xer_fx_apply ? xer_fx_apply : \"\",\n                                xer_fx_apply && *xer_fx_apply ? \"'\" : \"\",\n                                xer_postprocess ? \":postprocess=1\" : \"\",\n                                xer_analyze ? \":analyze=1\" : \"\");\n        if (xer) { av_freep(dst); *dst = xer; }\n    }\n    return *dst ? 0 : AVERROR(ENOMEM);\n}\n\nstatic int parse_matrix_coeffs")

# --- fftools/ffplay.c --------------------------------------------------------
xs_edit("fftools/ffplay.c" "static char *afilters = NULL;"
        "static char *afilters = NULL;\nstatic const char *xer_connect = NULL;\nstatic const char *xer_fx_apply = NULL;\nstatic int xer_postprocess = 0;\nstatic int xer_analyze = 0;\nstatic char *xer_afilters_built;\nstatic const char *xer_afilters(void)\n{\n    if (xer_afilters_built)\n        return xer_afilters_built;\n    if (!xer_connect || !*xer_connect)\n        return afilters;\n    const char *colon = strrchr(xer_connect, ':');\n    char host[128] = \"127.0.0.1\";\n    int port = 7450;\n    if (colon) {\n        snprintf(host, sizeof(host), \"%.*s\", (int)(colon - xer_connect), xer_connect);\n        port = atoi(colon + 1);\n    } else {\n        snprintf(host, sizeof(host), \"%s\", xer_connect);\n    }\n    xer_afilters_built = av_asprintf( \"%s%sxersocket=host=%s:port=%d%s%s%s%s%s\",\n                afilters ? afilters : \"anull\", afilters ? \",\" : \"\",\n                host, port,\n                xer_fx_apply && *xer_fx_apply ? \":fx='\" : \"\",\n                xer_fx_apply && *xer_fx_apply ? xer_fx_apply : \"\",\n                xer_fx_apply && *xer_fx_apply ? \"'\" : \"\",\n                xer_postprocess ? \":postprocess=1\" : \"\",\n                xer_analyze ? \":analyze=1\" : \"\");\n    return xer_afilters_built ? xer_afilters_built : afilters;\n}")
xs_edit("fftools/ffplay.c" "    { \"af\",                 OPT_TYPE_STRING,          0, { &afilters }, \"set audio filters\", \"filter_graph\" },"
        "    { \"af\",                 OPT_TYPE_STRING,          0, { &afilters }, \"set audio filters\", \"filter_graph\" },\n    { \"xer-connect\",     OPT_TYPE_STRING,          0, { &xer_connect }, \"ServerAudio endpoint\", \"host:port\" },\n    { \"xer-fx-apply\",    OPT_TYPE_STRING,          0, { &xer_fx_apply }, \"ServerAudio effect(s) to apply\", \"effect[,effect...]\" },\n    { \"xer-postprocess\", OPT_TYPE_BOOL,            0, { &xer_postprocess }, \"ServerAudio postprocess pass\" },\n    { \"xer-analyzer\",    OPT_TYPE_BOOL,            0, { &xer_analyze }, \"ServerAudio analyzer report\" },")
xs_edit("fftools/ffplay.c" "configure_audio_filters(is, afilters,"
        "configure_audio_filters(is, xer_afilters(),")

message(STATUS "EpFfmpegXerSocket: libavxersocket + af_xersocket + -xer-* options applied")
