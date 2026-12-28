"""Sequential local worker. Each job owns an immutable edit and a pinned input list."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import sqlite3
import math
import subprocess
import tempfile
import uuid

from project import digest, inspect, load, write

ROOT = Path(__file__).resolve().parents[2]
BIN = ROOT / "third_party/prefix/bin"
EDITOR = ROOT / "out/build/windows-deps/bin/video_editor.exe"


def execute(args, timeout=120):
    env = os.environ.copy()
    env["PATH"] = str(BIN) + os.pathsep + env.get("PATH", "")
    result = subprocess.run(list(map(str, args)), env=env, capture_output=True, timeout=timeout,
                            encoding="utf8", errors="replace", stdin=subprocess.DEVNULL)
    if result.returncode:
        raise RuntimeError((result.stderr + result.stdout)[-2000:] or str(result.returncode))
    return result


def probe(file):
    return json.loads(execute([BIN / "ffprobe", "-v", "error", "-show_format", "-show_streams",
                               "-of", "json", Path(file).resolve()]).stdout)


def quality(file, expected=None, tolerance=0.1):
    info = probe(file)
    duration = float(info["format"]["duration"])
    video = next((s for s in info["streams"] if s["codec_type"] == "video"), None)
    if not video:
        raise ValueError("No video track")
    audio = [s for s in info["streams"] if s["codec_type"] == "audio"]
    if duration <= 0 or (expected is not None and abs(duration-expected) > tolerance):
        raise ValueError(f"Duration mismatch {duration} / {expected}")
    cmd = [BIN / "ffmpeg", "-nostdin", "-hide_banner", "-xerror", "-i", Path(file).resolve(),
           "-vf", "blackdetect=d=0.5:pix_th=0.10"]
    if audio:
        cmd += ["-af", "silencedetect=n=-50dB:d=1,ebur128=peak=true"]
    log = execute(cmd + ["-f", "null", "-"], timeout=None).stderr
    alerts = [line.strip() for line in log.splitlines()
              if any(k in line for k in ("black_start:", "silence_start:", "silence_end:"))]
    return dict(duration=duration, width=video["width"], height=video["height"],
                audio_tracks=len(audio), color={k: video.get(k, "unknown") for k in
                ("color_space", "color_range", "color_transfer", "color_primaries")},
                review=alerts, loudness=log.rsplit("Summary:", 1)[1].strip()
                if audio and "Summary:" in log else None, sha256=digest(Path(file)))


def duration_for_export(data, report):
    start, end = data.get("work_in", 0), data.get("work_out", 0)
    duration = report["duration"]
    if end > start:
        duration = min(duration, end)-max(0, start)
    if duration <= 0:
        raise ValueError("Empty export range")
    return duration


def budget(data, report, target, profile):
    seconds = duration_for_export(data, report)
    # Same nominal video/audio rates as the native master and draft.
    # A VBR encode can exceed the estimate, so this is advisory.
    bitrate = {"master": 8000000, "draft": 2000000}[profile] + 128000
    estimate = math.ceil(seconds * bitrate / 8 * 1.1)
    free = shutil.disk_usage(target.parent).free
    return dict(duration=seconds, estimate_bytes=estimate, free_bytes=free,
                warning="Low disk space" if free < estimate else None)


def preflight(edit, target, profile):
    data = load(edit)
    report = inspect(data)
    path = Path(target).resolve()
    issues = report["issues"]
    if path.exists() or not path.parent.is_dir() or path.suffix.lower() != ".mp4":
        issues.append("Select a new MP4 in an existing directory")
    if not EDITOR.is_file():
        issues.append("Build video_editor first")
    for exe in ("ffmpeg", "ffprobe"):
        if not (BIN / (exe + (".exe" if os.name == "nt" else ""))).is_file():
            issues.append("Missing " + exe)
    if issues:
        raise ValueError(issues)
    # Validate the same resolved snapshot that the worker will receive.
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        snapshot = Path(tmp) / "preflight.xerproj"
        write(snapshot, data)
        execute([EDITOR, "--preflight", snapshot])
    return dict(profile=profile, target=str(path), sources=len(report["usage"]),
                gaps=report["short_gaps"], **budget(data, report, path, profile))


def database(path):
    db = sqlite3.connect(path, timeout=10)
    db.execute("""CREATE TABLE IF NOT EXISTS jobs (
        id INTEGER PRIMARY KEY, target TEXT UNIQUE, profile TEXT, snapshot TEXT,
        inputs TEXT, state TEXT, token TEXT, result TEXT)""")
    db.execute("""CREATE TABLE IF NOT EXISTS job_runtime (
        job INTEGER PRIMARY KEY REFERENCES jobs(id), fingerprint TEXT NOT NULL)""")
    db.row_factory = sqlite3.Row
    return db


def runtime():
    folder = EDITOR.parent / "assets" / "extensions"
    return dict(editor=digest(EDITOR), packages={
        file.name: digest(file) for file in sorted(folder.glob("*.xexrj"))})


def passport(db, job_id):
    row = db.execute("SELECT * FROM jobs WHERE id=? AND state='done'", (job_id,)).fetchone()
    if not row:
        raise ValueError("Expected completed job")
    qc = json.loads(row["result"])
    output = Path(row["target"])
    if digest(output) != qc["sha256"]:
        raise ValueError("Published file was modified")
    data = json.loads(row["snapshot"])
    # Do not include local paths or the edit itself in the report.
    return dict(job=job_id, output=output.name, profile=row["profile"],
                snapshot_sha256=hashlib.sha256(row["snapshot"].encode("utf8")).hexdigest(),
                sources=sorted(json.loads(row["inputs"]).values()),
                canvas=data.get("canvas", {}), work_in=data.get("work_in", 0),
                work_out=data.get("work_out", 0), qc=qc)


def add(db, project, target, profile, pin=False):
    data = load(project)
    report = inspect(data)
    if report["issues"]:
        raise ValueError(report["issues"])
    target = Path(target).resolve()
    if target.suffix.lower() != ".mp4" or target.exists() or not target.parent.is_dir():
        raise ValueError("Choose a new .mp4 in an existing folder")
    if profile not in ("master", "draft"):
        raise ValueError("Invalid profile")
    space = budget(data, report, target, profile)
    pinned = runtime() if pin else None
    inputs = {path: digest(Path(path)) for path in report["usage"]}
    with db:
        db.execute("BEGIN IMMEDIATE")
        if any(os.path.normcase(r[0]) == os.path.normcase(str(target))
               for r in db.execute("SELECT target FROM jobs")):
            raise ValueError("Output already reserved by a job")
        job = db.execute("INSERT INTO jobs(target,profile,snapshot,inputs,state) VALUES(?,?,?,?,'queued')",
                         (str(target), profile, json.dumps(data), json.dumps(inputs)))
        if pin:
            db.execute("INSERT INTO job_runtime VALUES(?,?)", (job.lastrowid, json.dumps(pinned)))
    return dict(id=job.lastrowid, target=str(target), profile=profile, pinned=pin, **space)


def recover(db, job_id):
    """Reconcile an interrupted publish without replacing an existing file."""
    row = db.execute("SELECT * FROM jobs WHERE id=? AND state='publishing'", (job_id,)).fetchone()
    if not row:
        raise ValueError("Expected job awaiting publication")
    target = Path(row["target"])
    # Hash outside the transaction. A live publisher must still own the token
    # and state under the writer lock, so a concurrent completion wins.
    if target.exists():
        if digest(target) != json.loads(row["result"])["sha256"]:
            raise ValueError("Output differs from the checked render. Leave it untouched.")
        state = "done"
    else:
        state = "queued"
    with db:
        n = db.execute("""UPDATE jobs SET state=?, token=NULL,
                      result=CASE WHEN ?='done' THEN result ELSE NULL END
                      WHERE id=? AND token=? AND state='publishing'""",
                       (state, state, job_id, row["token"])).rowcount
        if not n:
            raise ValueError("Job changed during recovery")
    return dict(id=job_id, state=state)


def retry(db, job_id):
    with db:
        n = db.execute("""UPDATE jobs SET state='queued',token=NULL,result=NULL
                          WHERE id=? AND state IN ('failed','running')""", (job_id,)).rowcount
        if not n:
            raise ValueError("Expected failed or interrupted job")
    return dict(requeued=job_id)


def drain(db):
    # New submissions belong to the next batch.
    limit = db.execute("SELECT max(id) FROM jobs WHERE state='queued'").fetchone()[0]
    completed = []
    while limit is not None:
        result = run(db, limit)
        if result["state"] == "idle":
            break
        completed.append(result["id"])
    return dict(completed=completed)


def run(db, limit=None):
    token = uuid.uuid4().hex
    with db:
        row = db.execute("""UPDATE jobs SET state='running',token=? WHERE id=(
            SELECT min(id) FROM jobs WHERE state='queued' AND (? IS NULL OR id<=?))
            RETURNING *""", (token, limit, limit)).fetchone()
    if row is None:
        return dict(state="idle")
    target = Path(row["target"])
    try:
        data = json.loads(row["snapshot"])
        pinned = db.execute("SELECT fingerprint FROM job_runtime WHERE job=?", (row["id"],)).fetchone()
        report = inspect(data)
        if target.exists() or report["issues"]:
            raise ValueError("Occupied output or missing source")
        for path, expected in json.loads(row["inputs"]).items():
            if digest(Path(path)) != expected:
                raise ValueError("Source changed: " + path)
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            project, output = Path(tmp)/"snapshot.xerproj", Path(tmp)/"render.mp4"
            write(project, data)
            current = runtime()
            if pinned and current != json.loads(pinned[0]):
                raise ValueError("Editor or packaged extensions changed since submission")
            execute([EDITOR, "--preflight", project])
            mode = "--export-draft" if row["profile"] == "draft" else "--export"
            execute([EDITOR, mode, project, output], timeout=None)
            duration = duration_for_export(data, report)
            qc = quality(output, duration, max(.1, 2/report["fps"]))
            for path, expected in json.loads(row["inputs"]).items():
                if digest(Path(path)) != expected:
                    raise ValueError("Source changed during rendering: " + path)
            if pinned and current != runtime():
                raise ValueError("Editor or packaged extensions changed during rendering")
            qc["runtime"] = current
            qc["pinned"] = bool(pinned)
            # Persist the verified hash BEFORE the filesystem operation. SQLite
            # cannot roll back a rename if the process exits before COMMIT.
            with db:
                n = db.execute("""UPDATE jobs SET state='publishing',result=?
                                WHERE id=? AND token=? AND state='running'""",
                               (json.dumps(qc), row["id"], token)).rowcount
                if not n:
                    raise ValueError("Job superseded")
            with db:
                n = db.execute("""UPDATE jobs SET state='done',token=NULL
                                WHERE id=? AND token=? AND state='publishing'""",
                               (row["id"], token)).rowcount
                if not n:
                    raise ValueError("Job superseded")
                # Publish exclusively, never replace an output created by another program.
                if os.name == "nt":
                    os.rename(output, target)  # Windows fails if the destination exists.
                else:
                    os.link(output, target)
        return dict(id=row["id"], state="done", target=str(target), qc=qc)
    except Exception as e:
        with db:
            db.execute("UPDATE jobs SET state='failed',result=? WHERE id=? AND token=? AND state='running'",
                       (str(e), row["id"], token))
        raise


def listing(db):
    return [dict(r) for r in db.execute("SELECT id,target,profile,state,result FROM jobs ORDER BY id")]
