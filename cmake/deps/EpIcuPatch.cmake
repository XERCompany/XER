# EpIcuPatch.cmake — PATCH_COMMAND for the icu EP.
#
# ICU's autotools build carries upstream rules for tools and shared-library
# packaging that XER does not use. escapesrc is a legacy source-escaping
# helper (dropped by downstream Windows ports); the data resource rule also
# has a missing dependency on the generated package list, which makes
# parallel Windows builds race.
#
#   cmake -DSRC=<checkout> -P EpIcuPatch.cmake

if(NOT SRC)
    message(FATAL_ERROR "EpIcuPatch: SRC required")
endif()

# ExternalProject's URL extraction strips the archive's single top-level
# `icu/` directory, while the EP layout below (and the former git checkout)
# expects that root to be present. Restore it before looking for source/ so
# the same DIR works for both download forms.
if(EXISTS "${SRC}/source" AND NOT EXISTS "${SRC}/icu/source")
    file(GLOB _icu_entries RELATIVE "${SRC}" "${SRC}/*")
    file(MAKE_DIRECTORY "${SRC}/icu")
    foreach(_entry IN LISTS _icu_entries)
        if(NOT _entry STREQUAL "icu")
            file(RENAME "${SRC}/${_entry}" "${SRC}/icu/${_entry}")
        endif()
    endforeach()
endif()

if(EXISTS "${SRC}/icu4c/source")
    set(ICU_SOURCE_ROOT "${SRC}/icu4c/source")
elseif(EXISTS "${SRC}/icu/source")
    set(ICU_SOURCE_ROOT "${SRC}/icu/source")
else()
    message(FATAL_ERROR "EpIcuPatch: ICU source tree not found under ${SRC}")
endif()

function(icu_replace file match replace)
    file(READ "${file}" _text)
    string(FIND "${_text}" "${match}" _pos)
    if(_pos EQUAL -1)
        if(NOT replace STREQUAL "")
            string(FIND "${_text}" "${replace}" _done)
            if(_done EQUAL -1)
                message(FATAL_ERROR "EpIcuPatch: pattern not found in ${file}")
            endif()
        endif()
    else()
        string(REPLACE "${match}" "${replace}" _text "${_text}")
        file(WRITE "${file}" "${_text}")
    endif()
endfunction()

icu_replace("${ICU_SOURCE_ROOT}/tools/Makefile.in"
"ifneq (@platform_make_fragment_name@,mh-cygwin-msvc)
SUBDIRS += escapesrc
endif"
"# XER: escapesrc is a legacy source-escaping helper unused by the static build.")

icu_replace("${ICU_SOURCE_ROOT}/data/Makefile.in"
"## Include the main build rules for data files
include $(top_builddir)/$(subdir)/rules.mk


ifeq ($(ENABLE_SO_VERSION_DATA),1)"
"## Include the main build rules for data files

include $(top_builddir)/$(subdir)/rules.mk

PKGDATA_LIST = $(TMP_DIR)/icudata.lst

ifeq ($(ENABLE_SO_VERSION_DATA),1)")

icu_replace("${ICU_SOURCE_ROOT}/data/Makefile.in"
"$(SO_VERSION_DATA) : $(MISCSRCDIR)/icudata.rc | $(TMP_DIR)/dirs.timestamp"
"$(SO_VERSION_DATA) : $(MISCSRCDIR)/icudata.rc $(PKGDATA_LIST)")

icu_replace("${ICU_SOURCE_ROOT}/data/Makefile.in"
"PKGDATA_LIST = $(TMP_DIR)/icudata.lst


#####################################################"
"

#####################################################")

# Windows hosts may not grant symlink privileges. Keep both ICU lookup
# layouts and propagate any failed copy to make.
if(CMAKE_HOST_WIN32)
    icu_replace("${ICU_SOURCE_ROOT}/Makefile.in"
[=[	cd $(DESTDIR)$(pkglibdir)/..; \
	    $(RMV) current && ln -s $(VERSION) current; \
	    $(RM) Makefile.inc && ln -s current/Makefile.inc Makefile.inc; \
	    $(RM) pkgdata.inc && ln -s current/pkgdata.inc pkgdata.inc]=]
[=[	cd $(DESTDIR)$(pkglibdir)/.. && \
	    $(RMV) current && cp -R $(VERSION) current && \
	    $(RM) Makefile.inc && cp current/Makefile.inc Makefile.inc && \
	    $(RM) pkgdata.inc && cp current/pkgdata.inc pkgdata.inc]=])
endif()

message(STATUS "EpIcuPatch: patched")
