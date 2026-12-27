"""Rebuild a CTest label and save its provenance beside the JUnit results."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def snapshot():
    revision = git("rev-parse", "HEAD").decode().strip()
    diff = git("diff", "--binary", "HEAD", "--")
    files = git("ls-files", "--others", "--exclude-standard", "-z").split(b"\0")
    digest = hashlib.sha256(diff)
    for name in filter(None, files):
        digest.update(name + b"\0")
        path = ROOT / os.fsdecode(name)
        if path.is_file():
            digest.update(hashlib.sha256(path.read_bytes()).digest())
    return dict(revision=revision, dirty=bool(diff or any(files)),
                changes=digest.hexdigest(), version=(ROOT / "XER_VERSION.txt").read_text().strip())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--preset", required=True)
    parser.add_argument("--label", default="fast")
    args = parser.parse_args()
    build = args.build.resolve()
    tests = ["ctest", "--test-dir", str(build), "-L", args.label, "--no-tests=error"]
    selected = json.loads(subprocess.check_output(tests + ["--show-only=json-v1"]))["tests"]
    if not selected:
        sys.exit("No tests matched " + args.label)
    names = [test["name"] for test in selected]
    report = dict(preset=args.preset, label=args.label, targets=names,
                  started=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                  source=snapshot(), status="building")
    output = build / "Testing"
    output.mkdir(exist_ok=True)
    junit = output / "results.xml"
    junit.unlink(missing_ok=True)
    path = output / "provenance.json"

    def save(status):
        report["status"] = status
        path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
        print(status, path, flush=True)

    save("building")
    # XER registers each selected test under its executable target name.
    code = subprocess.call(["cmake", "--build", str(build), "--target", *names], cwd=ROOT)
    if code:
        save("build-failed")
        return code
    report["built"] = datetime.datetime.now(datetime.timezone.utc).isoformat()
    if snapshot() != report["source"]:
        save("stale")
        return 1
    os.environ["PATH"] = str(ROOT / "third_party/prefix/bin") + os.pathsep + os.environ["PATH"]
    code = subprocess.call(tests + ["--output-on-failure", "--output-junit", str(junit)])
    report["finished"] = datetime.datetime.now(datetime.timezone.utc).isoformat()
    if snapshot() != report["source"]:
        save("stale")
        return 1
    save("failed" if code else "passed")
    return code


if __name__ == "__main__":
    sys.exit(main())
