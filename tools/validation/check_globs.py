"""Exercise the real source globs in isolated, compiler-free Ninja builds."""
from pathlib import Path
import re
import subprocess
import tempfile

for module in ("xer", "javascript"):
    recipe = Path(__file__).resolve().parents[2] / "src" / module / "CMakeLists.txt"
    glob = re.search(r"file\(GLOB_RECURSE (\w+_SOURCES) CONFIGURE_DEPENDS[^)]*\)", recipe.read_text(encoding="utf8"))
    if not glob:
        raise RuntimeError(f"{module}: missing source glob")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        build = root / "build"
        (root / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(probe NONE)\n" + glob[0]
            + '\nfile(WRITE names.txt "${' + glob[1] + '}")\n', encoding="utf8")
        subprocess.run(["cmake", "-G", "Ninja", "-S", tmp, "-B", build], check=True)
        probe = root / "add.cc"
        for add in (True, False):
            if add:
                probe.touch()
            else:
                probe.unlink()
            subprocess.run(["cmake", "--build", build], check=True)
            if ("add.cc" in (root / "names.txt").read_text()) != add:
                raise RuntimeError(f"{module}: stale build after add={add}")
        print(module, "add/remove OK")
