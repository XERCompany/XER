"""Integration test. Uses local synthetic audio."""
import array
import json
import math
import os
from pathlib import Path
import subprocess
import time
import sys
import tempfile
import wave

root = Path(__file__).resolve().parents[3]
app = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root/"out/build/windows-deps/bin"

def run(*args):
    result = subprocess.run(args, timeout=90, stdout=subprocess.PIPE,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    if result.returncode:
        print(result.stdout.decode(errors="replace"), file=sys.stderr)
        result.check_returncode()
    return result.stdout


def check(folder):
    os.environ["LOCALAPPDATA"] = str(folder)
    os.environ["XER_SURROUND_TEST"] = "1"
    rate = 48000
    audio = folder/"source.wav"
    with wave.open(str(audio), "wb") as stream:
        stream.setparams((1, 2, rate, 0, "NONE", ""))
        tone = array.array("h", (round(8000*math.sin(2*math.pi*1400*i/rate))
                                 for i in range(rate*2)))
        stream.writeframes(tone.tobytes())

    src = folder/"scene.xerproj"
    dst = folder/"motion.xerproj"
    data = dict(version=2, canvas=dict(width=128, height=96, fps_num=25, fps_den=1),
                tracks=[dict(kind="video", name="V1"), dict(kind="audio", name="A1")],
                clips=[dict(id="matte", track=0, source="", source_kind="color_matte",
                            source_param="#228866", timeline_start=0, duration=2),
                       dict(id="probe-audio", track=1, source=str(audio),
                            timeline_start=0, duration=2)])
    src.write_text(json.dumps(data), encoding="utf8")
    server = subprocess.Popen([app/"DynamicContentServer.exe", "--auto"],
                              creationflags=subprocess.CREATE_NO_WINDOW)
    editor = app/"video_editor.exe"
    try:
        time.sleep(1)
        if server.poll() is not None:
            raise RuntimeError(f"Test server exited early ({server.returncode})")
        worker = subprocess.Popen([editor, "--surround-check", src, dst],
                                  creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            run(app/"Surround3DStudio.exe", "--probe")
            if worker.wait(timeout=15):
                raise RuntimeError("Editor could not commit spatial edit")
        finally:
            if worker.poll() is None:
                worker.kill()
                worker.wait()
    finally:
        if server.poll() is None:
            server.terminate()
            server.wait()
    position = json.loads(dst.read_text(encoding="utf8"))["clips"][1]["spatial"]
    assert position["enabled"] and len(position["keys"]) == 4
    movie = folder/"check.mp4"
    run(editor, "--export", dst, movie)
    subprocess.run([app/"Surround3DStudio.exe", "--check-pan"], cwd=folder, check=True,
                   timeout=60, creationflags=subprocess.CREATE_NO_WINDOW)
    print("PASS project save, undo/redo, reload, render and channel movement")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        check(Path(directory))
