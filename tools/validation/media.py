"""Generate small fixtures and cross-check XER decode, timestamps and A/V sync."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
import numpy as np

root = Path(__file__).resolve().parents[2]
os.environ["PATH"] = str(root / "third_party/prefix/bin") + os.pathsep + os.environ["PATH"]
work = Path(sys.argv[1]).resolve()
work.mkdir(exist_ok=True, parents=True)
exe = root / "out/build/windows-deps/bin/XER_DecodeFrame.exe"


def run(*args):
    return subprocess.check_output(list(map(str, args)), cwd=work, timeout=180)


def ff(*args):
    return run("ffmpeg", "-nostdin", "-v", "error", "-y", *args)


def probe(path):
    return json.loads(run("ffprobe", "-v", "error", "-select_streams", "v",
                          "-show_entries", "frame=best_effort_timestamp,pict_type",
                          "-of", "json", path))["frames"]


def decode():
    src = "variable.mp4"
    ff("-f", "lavfi", "-i", "testsrc2=size=96x64:rate=30:duration=3",
       "-vf", "select=if(lt(n\\,45)\\,1\\,not(mod(n\\,3)))", "-fps_mode", "vfr",
       "-c:v", "libx264", "-threads", "1", "-bf", "3", src)
    frames = probe(src)
    assert any(f["pict_type"] == "B" for f in frames)
    expected = [f["best_effort_timestamp"] for f in frames]
    assert len(set(np.diff(expected))) > 1 and len(expected) == 60
    output = run(exe, src, "--all").decode().splitlines()
    records = [line.split() for line in output if len(line.split()) == 4 and line[0].isdigit()]
    assert [int(row[0]) for row in records] == expected, records[:2]
    assert run(exe, src).decode().strip().endswith(records[0][-1])
    hashes = [row[-1] for row in records]
    assert len(set(hashes)) > 20
    ref = work / "reference.json"
    corpus = dict(source=hashlib.sha256((work/src).read_bytes()).hexdigest(), rgba=hashes)
    if ref.exists():
        assert json.loads(ref.read_text()) == corpus, "decode changed"
    else:
        ref.write_text(json.dumps(corpus, indent=2))
    import av
    with av.open(str(work/src)) as container:
        stream = container.streams.video[0]
        for pts in [expected[0],expected[len(frames)//2],expected[-1]]:
            container.seek(pts, stream=stream)
            frame = next(f for f in container.decode(stream) if f.pts >= pts)
            assert frame.pts == pts
    print(json.dumps(dict(frames=len(hashes), pts=expected, b_frames=sum(
        f["pict_type"]=="B" for f in frames))), flush=True)


def sync(path):
    pixels = ff("-i", path, "-vf", "scale=1:1,format=gray", "-f", "rawvideo", "-")
    audio = ff("-i", path, "-ac", "1", "-ar", "48000", "-f", "f32le", "-")
    flashes = np.flatnonzero(np.frombuffer(pixels, np.uint8) > 150) / 25
    hits = np.flatnonzero(np.abs(np.frombuffer(audio, np.float32)) > .25) / 48000
    assert len(flashes) and len(hits)
    offsets = []
    for mark in (1, 119):
        video = flashes[np.abs(flashes-mark) < .4][0]
        sound = hits[np.abs(hits-mark) < .4][0]
        offsets.append(float((sound-video)*1000))
    print(json.dumps(dict(file=path, offsets_ms=offsets, drift_ms=offsets[1]-offsets[0])), flush=True)
    assert max(map(abs,offsets)) <= 40 and abs(offsets[1]-offsets[0]) <= 40


def segments():
    src = "markers.mp4"
    ff("-f","lavfi","-i","color=black:s=160x96:r=25:d=120",
       "-f","lavfi","-i","aevalsrc=if(between(t\\,1\\,1.04)+between(t\\,119\\,119.04)\\,0.8*sin(2*PI*800*t)\\,0):s=48000:d=120",
       "-vf","drawbox=color=white:t=fill:enable=eq(n\\,25)+eq(n\\,2975)",
       "-c:v","libx264","-g","25","-c:a","aac",src)
    sync(src)
    # Simulate interruption after the first committed segment. Include the
    # source bytes, project and codec settings in the resume identity.
    def build(project, stop=False):
        identity = hashlib.sha256((work/src).read_bytes()+project+b"h264-25-pcm-48k-v1").hexdigest()
        manifest = []
        for i in range(2):
            part = f"{identity}-{i}.mkv"
            if not (work/part).exists():
                ff("-ss",str(i*60),"-i",src,"-t","60","-c:v","libx264",
                   "-c:a","pcm_s16le","partial.mkv")
                os.replace(work/"partial.mkv",work/part)
            manifest.append("file " + part)
            if stop:
                return identity
        (work/"parts.txt").write_text("\n".join(manifest)+"\n")
        ff("-f","concat","-safe","1","-i","parts.txt","-c:v","copy","-c:a","aac","resumed.mp4")
        return identity
    original = build(b"v1", True)
    assert build(b"edited", True) != original
    assert build(b"v1") == original
    sync("resumed.mp4")
    pts = [f["best_effort_timestamp"] for f in probe("resumed.mp4")]
    assert len(pts)==3000 and len(set(np.diff(pts)))==1


def fallback():
    # Inject an unavailable encoder, then create a fresh output via software.
    dest = "fallback.mp4"
    try:
        ff("-i", "markers.mp4", "-an", "-c:v", "xer_unavailable_encoder", dest)
    except subprocess.CalledProcessError:
        ff("-i", "markers.mp4", "-an", "-c:v", "libx264", dest)
        frames = probe(dest)
        assert len(frames) == 3000
        print(json.dumps(dict(reason="unavailable encoder (injected)", codec="libx264",
                              frames=len(frames))))
    else:
        raise AssertionError("unavailable encoder unexpectedly worked")


def hardware():
    for name,flags,codec in [("cpu", [], "libx264"), ("gpu", ["-hwaccel","cuda",
            "-hwaccel_output_format","cuda"], "h264_nvenc")]:
        dest = name+".mp4"
        t = time.perf_counter()
        try:
            ff(*flags,"-i","markers.mp4","-vf","scale_cuda=320:192" if flags else "scale=320:192",
               "-an","-c:v",codec,dest)
        except subprocess.CalledProcessError as error:
            if not flags:
                raise
            print(json.dumps(dict(fallback="libx264", reason=str(error))), flush=True)
            assert len(probe("cpu.mp4")) == 3000
            return
        seconds = time.perf_counter()-t
        assert len(probe(dest))==3000
        print(json.dumps(dict(backend=name, seconds=seconds)), flush=True)


if __name__ == "__main__":
    for name in sys.argv[2:] or ["decode","segments","hardware"]:
        {"decode":decode,"segments":segments,"hardware":hardware,"fallback":fallback}[name]()
