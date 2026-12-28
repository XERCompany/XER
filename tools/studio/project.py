"""Read XER project JSON, preserving unknown fields in derived copies."""
import hashlib
import json
import math
import shutil
from collections import defaultdict
from pathlib import Path


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def read(path):
    return json.loads(Path(path).read_text(encoding="utf-8-sig"))


def write(path, obj):
    with Path(path).open("x", encoding="utf8") as f:
        json.dump(obj, f, indent=2, ensure_ascii=False, allow_nan=False)


def media(clip):
    return (clip.get("source_kind", "media") == "media"
            and not clip.get("adjustment") and not clip.get("compound"))


def load(path):
    path = Path(path).resolve()
    data = read(path)
    if data.get("version", 2) not in (1, 2) or data.get("sequences"):
        raise ValueError("Use a flat XER v1/v2 timeline")
    seen = set()
    for clip in data["clips"]:
        if clip.get("compound"):
            raise ValueError("Flatten compound clips before packaging")
        if clip["id"] in seen or not 0 <= clip["track"] < len(data["tracks"]):
            raise ValueError("Duplicate ID or unknown track")
        seen.add(clip["id"])
        t, d = clip["timeline_start"], clip["duration"]
        if not (math.isfinite(t+d) and t >= 0 and d > 0):
            raise ValueError("Invalid time on " + clip["id"])
        if media(clip):
            if not clip.get("source"):
                raise ValueError("Empty media path on " + clip["id"])
            clip["source"] = str((path.parent / clip["source"]).resolve())
    return data


def inspect(data, max_gap=3):
    c = data.get("canvas", {})
    fps = c.get("fps_num", 30) / c.get("fps_den", 1)
    usage, lanes = defaultdict(list), defaultdict(list)
    gaps, issues = [], []
    end = 0
    for clip in data["clips"]:
        t = clip["timeline_start"]
        end = max(end, t + clip["duration"])
        lanes[clip["track"]].append(clip)
        if media(clip):
            usage[clip["source"]].append(dict(id=clip["id"], start=t, track=clip["track"]))
    for track, clips in lanes.items():
        prev = None
        for clip in sorted(clips, key=lambda a: a["timeline_start"]):
            t = clip["timeline_start"]
            if prev is not None and 1e-6 < (t-prev)*fps <= max_gap+1e-6:
                gaps.append(dict(track=track, start=prev, frames=round((t-prev)*fps, 4)))
            prev = max(prev or 0, t + clip["duration"])
    for source in usage:
        if not Path(source).is_file():
            issues.append(dict(missing=source, clips=usage[source]))
    if not end:
        issues.append("Empty timeline")
    return dict(duration=end, fps=fps, issues=issues, usage=usage, short_gaps=gaps,
                unique_bytes=sum(Path(p).stat().st_size for p in usage if Path(p).is_file()))


def compare(a, b):
    left, right = ({c["id"]: c for c in d["clips"]} for d in (a, b))
    changes = []
    for key in sorted(left.keys() | right.keys()):
        old, new = left.get(key), right.get(key)
        if old != new:
            changes.append(dict(id=key, kind="added" if not old else "removed" if not new else "edited",
                                before=old, after=new))
    return dict(clips=changes, other_fields=sorted(k for k in a.keys() | b.keys()
                if k != "clips" and a.get(k) != b.get(k)),
                order_changed=list(left) != list(right))


def package(project, folder):
    data = load(project)
    report = inspect(data)
    if report["issues"]:
        raise ValueError(report["issues"])
    folder = Path(folder).resolve()
    folder.mkdir()
    (folder / "media").mkdir()
    mapping, checks = {}, {}
    for source in report["usage"]:
        src = Path(source)
        key = digest(src)
        name = "media/" + key + src.suffix.lower()
        if name not in checks:
            shutil.copyfile(src, folder / name)
            if digest(folder / name) != key:
                raise ValueError("Copy failed verification: " + source)
            checks[name] = key
        mapping[source] = name
    for clip in data["clips"]:
        if media(clip):
            clip["source"] = mapping[clip["source"]]
    data["media_root"] = "project"
    write(folder / "edit.xerproj", data)
    checks["edit.xerproj"] = digest(folder / "edit.xerproj")
    write(folder / "checks.json", checks)
    return dict(files=len(checks), project=str(folder / "edit.xerproj"),
                external_dependencies="Fonts, LUTs, plugins and sidecars are not bundled")


def verify(folder):
    folder = Path(folder).resolve()
    checks = read(folder / "checks.json")
    if "edit.xerproj" not in checks:
        raise ValueError("Incomplete manifest")
    # The manifest must cover every original in the portable edit.
    data = read(folder / "edit.xerproj")
    if data.get("media_root") != "project":
        raise ValueError("Expected portable project")
    for clip in data["clips"]:
        if media(clip) and clip["source"] not in checks:
            raise ValueError("Unlisted source: " + clip["source"])
    bad = []
    for name, expected in checks.items():
        p = (folder / name).resolve()
        if not p.is_relative_to(folder) or not p.is_file() or digest(p) != expected:
            bad.append(name)
    if bad:
        raise ValueError("Missing or modified: " + str(bad))
    return dict(verified=len(checks))


def relink(project, old, new, destination=None):
    data = load(project)
    old, new = Path(old).resolve(), Path(new).resolve()
    changed = {}
    for source in inspect(data)["usage"]:
        p = Path(source)
        if not p.is_relative_to(old):
            continue
        candidate = (new / p.relative_to(old)).resolve()
        if not candidate.is_relative_to(new) or not candidate.is_file():
            raise ValueError("Missing replacement for " + source)
        if p.is_file() and digest(p) != digest(candidate):
            raise ValueError("Content differs: " + source)
        changed[source] = dict(path=str(candidate), original_verified=p.is_file())
    if not changed:
        raise ValueError("No matching paths")
    if destination:
        for clip in data["clips"]:
            if media(clip) and clip["source"] in changed:
                clip["source"] = changed[clip["source"]]["path"]
        write(destination, data)
    return changed
