"""XER Studio • local workflow commands, Python 3.11+."""
import argparse
import json
from pathlib import Path
import shutil
import sqlite3
import sys
import subprocess
import time
from contextlib import closing

import assist
import project
import render


def review(file, directory):
    src = Path(file)
    if src.suffix.lower() != ".mp4" or not src.is_file():
        raise ValueError("Select a local MP4")
    folder = Path(directory)
    folder.mkdir()
    copy = folder / "review.mp4"
    shutil.copyfile(src, copy)
    version = project.digest(copy)
    if project.digest(src) != version:
        raise ValueError("Copy verification failed")
    page = Path(__file__).with_name("review.html").read_text(encoding="utf8")
    (folder / "index.html").write_text(
        page.replace("__HASH__", version).replace("__SHORT__", version[:12]), encoding="utf8")
    return dict(page=str(folder / "index.html"), version=version)


def notes(edit, movie, comments, output, offset):
    payload = project.read(comments)
    if payload["version"] != project.digest(Path(movie)):
        raise ValueError("Comments refer to another export")
    marks = [dict(time=m["time"]+offset, name=m["name"]) for m in payload["notes"]]
    return assist.marked(edit, output, marks)


def live(output):
    # Append and flush each line so a stopped session retains the logged events.
    with Path(output).open("x", encoding="utf8") as f:
        start = time.monotonic()
        print("Enter a label or press Enter. Type /stop to finish.", file=sys.stderr)
        for line in sys.stdin:
            if line.strip() == "/stop":
                break
            event = dict(time=round(time.monotonic()-start, 3), name=line.strip() or "Mark")
            print(json.dumps(event, ensure_ascii=False), file=f, flush=True)
    return dict(log=output)


def run(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest="op", required=True)
    def cmd(name, fields, help_text):
        p = subs.add_parser(name, help=help_text)
        for field in fields.split():
            p.add_argument(field)
        return p
    cmd("inspect", "edit", "Media usage, missing paths, gaps and storage")
    cmd("open", "edit", "Open in native XER Editor")
    cmd("preflight", "edit target", "Check export inputs, destination and space").add_argument(
        "--profile", choices=["draft", "master"], default="master")
    cmd("diff", "edit other", "Compare two edits by clip ID")
    cmd("package", "edit folder", "Copy and verify original media")
    cmd("verify", "folder", "Verify a package against checks.json")
    cmd("relink", "edit old new", "Preview path changes").add_argument("--write", metavar="NEW_PROJECT")
    p = cmd("add", "db edit target", "Queue a snapshot")
    p.add_argument("--profile", choices=["draft","master"], default="master")
    p.add_argument("--pin", action="store_true", help="Require same editor and packaged extensions")
    cmd("passport", "db", "Verify completed output and return a release report").add_argument("job", type=int)
    cmd("work", "db", "Claim and render one job")
    cmd("drain", "db", "Render the current batch, stopping on error")
    cmd("recover", "db", "Reconcile interrupted publication").add_argument("job", type=int)
    cmd("jobs", "db", "List job status and QC")
    cmd("retry", "db", "Requeue failed or interrupted job").add_argument("job", type=int)
    cmd("qc", "movie", "Decode and check video, silence, black frames and loudness")
    cmd("review", "movie folder", "Create offline mobile review folder")
    cmd("notes", "edit movie comments output", "Import versioned review notes").add_argument("--offset", type=float, default=0)
    cmd("live", "output", "Record timestamped events to JSONL")
    cmd("markers", "edit log output", "Add event log to project copy")
    cmd("beats", "edit tempo output", "Convert tempo map to markers")
    cmd("envelope", "movie", "RMS animation keys").add_argument("--hz", type=int, default=25)
    cmd("covers", "movie folder", "PNG cover candidates").add_argument("times", nargs="+", type=float)
    cmd("captions", "srt", "Find subtitle readability issues")
    cmd("review-ai", "edit predictions output", "Place uncertain detections on a timeline copy")
    cmd("confidence", "predictions", "Sort uncertain AI predictions").add_argument("--threshold", type=float, default=.65)
    p = cmd("models", "catalog", "Compare model peaks with memory budget")
    budget = p.add_mutually_exclusive_group()
    budget.add_argument("--free", type=int)
    budget.add_argument("--gpu", default=0, type=int)
    cmd("devices", "", "Probe local NVIDIA memory in MiB")
    p.add_argument("--reserve", default=512, type=int)
    p = cmd("extensions", "root", "Inventory extension sources and compare a lock file")
    p.add_argument("--lock")
    p.add_argument("--check")
    cmd("capabilities", "", "Report local binaries and codecs")
    a = parser.parse_args(argv)
    if a.op in ("add", "work", "jobs", "retry", "drain", "recover", "passport"):
        if a.op != "add" and not Path(a.db).is_file():
            raise ValueError("Missing job database")
        with closing(render.database(a.db)) as db:
            if a.op == "add":
                return render.add(db, a.edit, a.target, a.profile, a.pin)
            if a.op == "passport":
                return render.passport(db, a.job)
            if a.op == "work":
                return render.run(db)
            if a.op == "drain":
                return render.drain(db)
            if a.op == "recover":
                return render.recover(db, a.job)
            if a.op == "retry":
                return render.retry(db, a.job)
            return render.listing(db)
    if a.op == "open":
        path = Path(a.edit).resolve(strict=True)
        if not path.is_file() or path.suffix.lower() != ".xerproj":
            raise ValueError("Select a .xerproj file")
        process = subprocess.Popen([str(render.EDITOR), "--open", str(path)],
                                   cwd=path.parent, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return dict(project=str(path), pid=process.pid)
    if a.op == "review-ai":
        events = assist.confidence(a.predictions)
        return assist.marked(a.edit, a.output, (
            dict(time=e["time"], name="AI: lost track" if e.get("lost") else
                 f"AI: check confidence {e['confidence']:.0%}") for e in events))
    if a.op == "extensions":
        data = assist.extensions(a.root)
        if a.check and project.read(a.check) != data:
            raise ValueError("Extension inventory changed")
        if a.lock:
            project.write(a.lock, data)
        return data
    if a.op == "capabilities":
        binary = render.BIN / "ffmpeg"
        codecs = render.execute([binary, "-hide_banner", "-encoders"]).stdout
        return dict(editor=render.EDITOR.is_file(), ffmpeg=render.execute([binary, "-version"]).stdout.splitlines()[0],
                    compiled_encoders=[line.split()[1] for line in codecs.splitlines()
                                       if line.startswith((" V", " A")) and "=" not in line])
    return {
        "preflight": lambda: render.preflight(a.edit, a.target, a.profile),
        "inspect": lambda: project.inspect(project.load(a.edit)),
        "diff": lambda: project.compare(project.load(a.edit), project.load(a.other)),
        "package": lambda: project.package(a.edit, a.folder),
        "verify": lambda: project.verify(a.folder),
        "relink": lambda: project.relink(a.edit, a.old, a.new, a.write),
        "qc": lambda: render.quality(a.movie),
        "review": lambda: review(a.movie, a.folder),
        "notes": lambda: notes(a.edit, a.movie, a.comments, a.output, a.offset),
        "live": lambda: live(a.output),
        "markers": lambda: assist.marked(a.edit, a.output, (json.loads(l) for l in Path(a.log).read_text(encoding="utf8").splitlines())),
        "beats": lambda: assist.beats(a.edit, a.tempo, a.output),
        "envelope": lambda: assist.envelope(a.movie, a.hz),
        "covers": lambda: assist.covers(a.movie, a.folder, a.times),
        "captions": lambda: assist.captions(a.srt),
        "confidence": lambda: assist.confidence(a.predictions, a.threshold),
        "devices": assist.devices,
        "models": lambda: (assist.select_model(a.catalog, a.free, a.reserve)
                           if a.free is not None else assist.auto_models(a.catalog, a.gpu, a.reserve)),
    }[a.op]()


if __name__ == "__main__":
    try:
        print(json.dumps(run(), ensure_ascii=True, allow_nan=False, indent=2))
    except (OSError, ValueError, KeyError, RuntimeError, sqlite3.Error, TypeError, subprocess.TimeoutExpired,
            StopIteration, ZeroDivisionError) as error:
        print(json.dumps(dict(error=str(error) or "Invalid or missing stream")), file=sys.stderr)
        sys.exit(1)
