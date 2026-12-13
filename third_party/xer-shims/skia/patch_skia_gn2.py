import io, os
SKIA = r"C:\Users\Administrator\repos\XER\third_party\skia"
fp = os.path.join(SKIA, "gn/skia/BUILD.gn")
s = io.open(fp, encoding="utf-8").read()
old = """    if (is_clang) {
      foreach(dir, _include_dirs) {
        cflags += [
          "-imsvc",
          dir,
        ]
      }
    } else {
      include_dirs = _include_dirs
    }

    _lib_dirs = [
"""
new = """    _lib_dirs = [
"""
assert old in s
s = s.replace(old, new, 1)
old2 = """    ]
    }
    lib_dirs = _lib_dirs
"""
new2 = """    ]
    }

    if (is_clang) {
      foreach(dir, _include_dirs) {
        cflags += [
          "-imsvc",
          dir,
        ]
      }
    } else {
      include_dirs = _include_dirs
    }
    lib_dirs = _lib_dirs
"""
assert old2 in s
s = s.replace(old2, new2, 1)
io.open(fp, "w", encoding="utf-8", newline="\n").write(s)
print("OK")
