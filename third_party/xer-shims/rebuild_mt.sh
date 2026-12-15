#!/bin/bash
# Rebuild every cmake dep with the /MT runtime now enforced by the
# toolchain — cache override needed since CMAKE_MSVC_RUNTIME_LIBRARY was
# seeded /MD at each first configure.
export MSYS2_ARG_CONV_EXCL="*"
export PATH="/c/Program Files/Python313/Scripts:$PATH"
PFX=C:/tc/msvc-prefix
cd /c/tc/msvc-deps-build || exit 1
for d in */; do
    name=${d%/}
    case $name in icu|openssl|mupdf|ptp) continue;; esac  # non-cmake builds
    [ -f "$d/CMakeCache.txt" ] || continue
    ( cd "$d" && cmake . -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded >/dev/null 2>&1 \
        && ninja >/dev/null 2>&1 \
        && ninja install >/dev/null 2>&1 \
        && echo "OK $name" || echo "FAIL $name" ) &
    while [ $(jobs -r | wc -l) -ge 6 ]; do wait -n; done
done
wait
echo MT-REBUILD-DONE
