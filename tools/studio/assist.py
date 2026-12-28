"""Local editing helpers. Commands never write to the input project."""
import csv
import math
import os
import subprocess
import re
import tomllib
from pathlib import Path

from project import digest, load, read, write
from render import execute, BIN


def captions(path, cps=17, width=42):
    text = Path(path).read_text(encoding="utf-8-sig").strip()
    def seconds(stamp):
        h, m, s = stamp.replace(",", ".").split(":")
        if not 0 <= int(m) < 60 or not 0 <= float(s) < 60:
            raise ValueError("Invalid SRT timestamp")
        return int(h)*3600 + int(m)*60 + float(s)
    alerts, last = [], 0
    blocks = re.split(r"\n\s*\n", text)
    for block in blocks:
        index, timing, *lines = block.splitlines()
        start, end = map(seconds, timing.split("-->"))
        if not 0 <= start < end or not lines:
            raise ValueError("Invalid cue " + index)
        length = sum(len(line) for line in lines)
        speed = length / (end-start)
        issues = []
        if start < last:
            issues.append("overlap")
        if speed > cps:
            issues.append("speed")
        if len(lines) > 2 or max(map(len, lines)) > width:
            issues.append("layout")
        if issues:
            alerts.append(dict(cue=index, time=start, cps=round(speed, 2), issues=issues))
        last = max(last, end)
    return dict(cues=len(blocks), review=alerts)


def confidence(path, threshold=.65):
    if not 0 <= threshold <= 1:
        raise ValueError("Invalid threshold")
    review = []
    for row in read(path):
        t, score = row["time"], row["confidence"]
        if not (math.isfinite(t) and t >= 0 and 0 <= score <= 1):
            raise ValueError("Invalid prediction")
        if score < threshold or row.get("lost"):
            review.append(row)
    return sorted(review, key=lambda row: row["time"])


def marked(project, dest, marks):
    data = load(project)
    existing = data.setdefault("markers", [])
    end = max(c["duration"] + c["timeline_start"] for c in data["clips"])
    used = {round(m["time"], 6): m for m in existing}
    added = merged = 0
    for mark in marks:
        t = mark["time"]
        if not 0 <= t <= end or not isinstance(mark["name"], str) or not mark["name"].strip():
            raise ValueError("Invalid marker")
        if round(t, 6) in used:
            item = used[round(t, 6)]
            item["name"] = " / ".join(filter(None, (item.get("name"), mark["name"])))
            merged += 1
            continue
        item = dict(time=t, name=mark["name"])
        used[round(t, 6)] = item
        existing.append(item)
        added += 1
    existing.sort(key=lambda m: m["time"])
    write(dest, data)
    return dict(added=added, merged=merged)


def beats(project, tempo, dest):
    changes = read(tempo)
    if not changes or changes[0]["time"] != 0:
        raise ValueError("First tempo must start at zero")
    end = max(c["duration"] + c["timeline_start"] for c in load(project)["clips"])
    def grid():
        for i, change in enumerate(changes):
            start, bpm = change["time"], change["bpm"]
            stop = changes[i+1]["time"] if i+1 < len(changes) else end
            if not (0 <= start < stop <= end and 1 <= bpm <= 500):
                raise ValueError("Invalid tempo map")
            for j in range(math.ceil((stop-start)*bpm/60)):
                if start+j*60/bpm < stop:
                    yield dict(time=start+j*60/bpm, name=f"{bpm} BPM / {j+1}")
    return marked(project, dest, grid())


def envelope(file, hz=25):
    if not 1 <= hz <= 100:
        raise ValueError("Expected 1–100 keys per second")
    # Fixed-sized windows, independent of the input sample rate and channel count.
    import array
    import sys
    import subprocess
    cmd = [str(BIN / "ffmpeg"), "-nostdin", "-loglevel", "error", "-i", str(Path(file).resolve()),
           "-vn", "-ac", "1", "-ar", str(hz*480), "-f", "s16le", "-"]
    result = []
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as process:
        while raw := process.stdout.read(960):
            pcm = array.array("h", raw)
            if sys.byteorder != "little":
                pcm.byteswap()
            amp = math.sqrt(sum(v*v for v in pcm)/len(pcm))/32768
            result.append(dict(time=len(result)/hz, value=round(amp, 6)))
        if process.wait() or not result:
            raise ValueError("Audio decode failed")
    return result


def extensions(root):
    inventory = {}
    for manifest in sorted(Path(root).glob("*/manifest.toml")):
        cfg = tomllib.loads(manifest.read_text(encoding="utf8"))
        ext = cfg["extension"]
        key = ext["id"]
        if key in inventory:
            raise ValueError("Duplicate extension: " + key)
        folder = manifest.parent.resolve()
        paths = ["manifest.toml", ext["entry"], *cfg.get("files", {}).get("requires", [])]
        if ext.get("ui"):
            paths.append(ext["ui"])
        paths.extend(cfg.get("native", {}).get("sources", []))
        hashes = {}
        for relative in paths:
            f = (folder / relative).resolve()
            if not f.is_relative_to(folder) or not f.is_file():
                raise ValueError("Missing or external dependency: " + relative)
            hashes[relative] = digest(f)
        inventory[key] = dict(version=ext["version"], files=hashes,
                              permissions=cfg.get("permissions", "undeclared"))
    if not inventory:
        raise ValueError("No manifests found")
    return inventory


def devices():
    tool = (Path(os.environ["SystemRoot"]) / "System32" / "nvidia-smi.exe"
            if os.name == "nt" else "nvidia-smi")
    try:
        raw = subprocess.check_output(
            [str(tool), "--query-gpu=index,name,memory.free,memory.total",
             "--format=csv,noheader,nounits"], timeout=6, text=True,
            stderr=subprocess.PIPE, stdin=subprocess.DEVNULL)
    except (OSError, subprocess.SubprocessError) as exc:
        raise RuntimeError("NVIDIA telemetry unavailable. Specify --free in MiB.") from exc
    results = []
    for row in csv.reader(raw.splitlines(), skipinitialspace=True):
        if len(row) != 4 or not all(row[i].isdigit() for i in (0, 2, 3)):
            continue
        index, name, free, total = row
        if 0 <= int(free) <= int(total) and int(total):
            results.append(dict(index=int(index), name=name, free_mib=int(free),
                                total_mib=int(total)))
    if not results:
        raise ValueError("No GPU memory readings. Specify --free in MiB.")
    return results


def auto_models(catalog, index, reserve):
    device = next((g for g in devices() if g["index"] == index), None)
    if device is None:
        raise ValueError("GPU unavailable. Check the devices command.")
    return dict(device=device, **select_model(catalog, device["free_mib"], reserve))


def select_model(catalog, free_mib, reserve_mib):
    if not 0 <= reserve_mib <= free_mib:
        raise ValueError("Invalid VRAM budget")
    models = read(catalog)
    for item in models:
        if not item["name"] or type(item["peak_mib"]) is not int or item["peak_mib"] <= 0:
            raise ValueError("Invalid model")
    return dict(available_mib=free_mib-reserve_mib,
                fits=[m for m in models if m["peak_mib"] <= free_mib-reserve_mib],
                excluded=[m["name"] for m in models if m["peak_mib"] > free_mib-reserve_mib])


def covers(file, dest, times):
    folder = Path(dest)
    folder.mkdir()
    for i, t in enumerate(times):
        if not math.isfinite(t) or t < 0:
            raise ValueError("Invalid time")
        output = folder / f"cover-{i+1}.png"
        execute([BIN / "ffmpeg", "-nostdin", "-n", "-ss", str(t), "-i", Path(file).resolve(),
                 "-frames:v", "1", "-vf", "scale=640:-2", output])
        if not output.is_file():
            raise ValueError(f"No frame at {t}")
    return dict(covers=len(times), folder=str(folder))
