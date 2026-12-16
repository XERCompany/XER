# drops the cairo-script interpreter executables from the build — they are
# debugging utilities irrelevant to the cairo library, and their static
# link is broken under lld-link (csi symbols never reach the archive)
file(READ "${SRC}/util/meson.build" content)
string(REPLACE "subdir('cairo-script')" "# subdir('cairo-script') — disabled in XER build" content "${content}")
file(WRITE "${SRC}/util/meson.build" "${content}")
message(STATUS "cairo-script utils disabled")
