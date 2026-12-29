"""Offline render, routing, session and export checks using a generated test signal."""
from pathlib import Path
import array
import math
import subprocess
import sys
import tempfile
import wave

root = Path(__file__).resolve().parents[3]
bin_dir = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root/"out/build/windows-deps/bin"



def test(folder):
    with wave.open(str(folder/"input.wav"), "wb") as audio:
        audio.setparams((1, 2, 48000, 0, "NONE", ""))
        tone = array.array("h", (round(9000*math.sin(2*math.pi*1400*i/48000))
                                 for i in range(96000)))
        audio.writeframes(tone.tobytes())
    subprocess.run([bin_dir/"Surround3DStudio.exe", "--drop-test"], check=True, timeout=90,
                   cwd=folder, creationflags=subprocess.CREATE_NO_WINDOW)
    subprocess.run([bin_dir/"Surround3DStudio.exe", "--audio-test"], check=True, timeout=90,
                   cwd=folder, creationflags=subprocess.CREATE_NO_WINDOW)
    with wave.open(str(folder/"orbit.wav"), "rb") as audio:
        assert audio.getparams()[:4] == (2, 2, 44100, 88200)
    # FLAC STREAMINFO encodes rate, channels-1, bits-1 and sample count in 64 bits.
    with (folder/"orbit.flac").open("rb") as stream:
        header = stream.read(26)
    assert header[:4] == b"fLaC" and header[4] & 127 == 0
    info = int.from_bytes(header[18:26], "big")
    assert (info >> 44, (info >> 41) & 7, (info >> 36) & 31) == (48000, 1, 23)
    assert info & ((1 << 36) - 1) == 96000


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as d:
        test(Path(d))
