"""Compare common dependency recipes without merging platform-specific flags."""
from pathlib import Path
import re

base = Path(__file__).resolve().parents[1] / "build-deps"


def versions(path):
    text = path.read_text(encoding="utf8")
    variables = dict(re.findall(r'^set\((\w+)\s+([^\s)]+)\)', text, re.M))
    result = {}
    for name, body in re.findall(r"^(?:ep_\w+|xer_android_\w+_dep|ExternalProject_Add)\(([\w.-]+)\s+(.*?)^\)", text, re.M|re.S):
        tag = re.search(r"^\s*(?:GIT_TAG|TAG|URL)\s+([^ \n]+)",body,re.M)
        if tag:
            value = tag[1].strip('"')
            result[name.lower()] = re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m[1], m[0]), value)
    return result


if __name__ == "__main__":
    host, mobile = [versions(base/p/"CMakeLists.txt") for p in (".","native")]
    print("| Library | Windows | Android | Review |")
    print("|---|---|---|---|")
    for key in sorted(host.keys() & mobile.keys()):
        status = "same" if host[key] == mobile[key] else "verify source and ABI"
        if key == "ffmpeg" and host[key].endswith(f"ffmpeg-{mobile[key].removeprefix('n')}.tar.xz"):
            status = "same release, archive vs git tag"
        print(f"| {key} | {host[key]} | {mobile[key]} | {status} |")
    if not host.keys() & mobile.keys():
        raise SystemExit("No common recipes found")
