"""Generate tiny local ONNX graphs for CTest, without a model download or Python packages."""
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def varint(n):
    return bytes([(n & 127) | 128]) + varint(n >> 7) if n >= 128 else bytes([n])


def field(number, value):
    if isinstance(value, int):
        return varint(number << 3) + varint(value)
    return varint((number << 3) | 2) + varint(len(value)) + value


def tensor_info(name, dims, dtype=1):
    shape = b"".join(field(1, field(1 if isinstance(n, int) else 2, n)) for n in dims)
    tensor = field(1, dtype) + field(2, shape)
    return field(1, name) + field(2, field(1, tensor))


def graph(name, dims, output=None, scores=None, output_name=b"Y"):
    # Exercise the actual EP with Relu. For detector/CTC post-processing tests
    # a fixed initializer supplies known logits, but input dimensions are checked.
    node = field(1, b"X" if scores is None else b"scores") + field(2, output_name)
    node += field(4, b"Relu" if scores is None else b"Identity")
    body = field(1, node) + field(2, b"test")
    if scores is not None:
        init = b"".join(field(1, n) for n in output) + field(2, 1) + field(8, b"scores")
        body += field(5, init + field(9, struct.pack(f"<{len(scores)}f", *scores)))
    body += field(11, tensor_info(b"X", dims)) + field(12, tensor_info(output_name, output or dims))
    model = field(1, 7) + field(7, body) + field(8, field(2, 13))
    (directory / (name + ".onnx")).write_bytes(model)


def caption_models():
    # Follow the prefix IDs with Gather. The last row chooses the next ID:
    # EOS -> a -> " dog" -> " " + 0xd0 -> 0xaf -> EOS. A UTF-8 character
    # crosses a token boundary. Put a different output before the logits.
    graph("encoder", [1, 3, 4, 4], [1, 2, 3], [0.5] * 6, b"last_hidden_state")
    logits = [float(i == (j + 1) % 5) for j in range(5) for i in range(5)]
    init = field(1, 5) + field(1, 5) + field(2, 1) + field(8, b"table")
    init += field(9, struct.pack("<25f", *logits))
    gather = field(1, b"table") + field(1, b"input_ids") + field(2, b"logits") + field(4, b"Gather")
    cache = field(1, b"encoder_hidden_states") + field(2, b"cache") + field(4, b"Identity")
    body = field(1, gather) + field(1, cache) + field(2, b"decoder") + field(5, init)
    body += field(11, tensor_info(b"encoder_hidden_states", [1, 2, 3]))
    body += field(11, tensor_info(b"input_ids", [1, b"length"], 7))  # INT64
    body += field(12, tensor_info(b"cache", [1, 2, 3]))
    body += field(12, tensor_info(b"logits", [1, b"length", 5]))
    model = field(1, 7) + field(7, body) + field(8, field(2, 13))
    (directory / "decoder.onnx").write_bytes(model)
    vocab = {"<|endoftext|>": 0, "a": 1, "\u0120dog": 2, "\u0120\u00d0": 3, "\u00af": 4}
    (directory / "vocab.json").write_text(json.dumps(vocab), encoding="utf-8")
    (directory / "duplicate.json").write_text('{"<|endoftext|>":0,"a":0}', encoding="utf-8")
    (directory / "short.json").write_text('{"<|endoftext|>":0,"a":1}', encoding="utf-8")


with tempfile.TemporaryDirectory() as folder:
    directory = Path(folder)
    caption_models()
    graph("relu", [1, 3, 2, 2])
    graph("tile", [1, 3, 6, 6])
    graph("dynamic", [1, 3, b"height", b"width"])
    graph("vector", [1, 3, 4, 4], [1, 3], [3, 4, 0])
    graph("seg", [1, 3, 4, 4], [1, 2, 1, 2], [1, 0, 0, 1])
    graph("depth", [1, 3, 4, 4], [1, 1, 1, 2], [0.25, 0.75])
    graph("double", [1, 3, 2, 2], [1, 3, 4, 4], [1] * 16 + [0] * 32)
    graph("objects", [1, 3, 32, 32], [1, 5, 1], [16, 16, 12, 12, 0.9])
    graph("end_to_end", [1, 3, 32, 32], [1, 6], [8, 9, 24, 22, 0.9, 16])
    graph("no_objects", [1, 3, 32, 32], [0, 6], [])
    graph("rec", [1, 3, 32, 128], [1, 4, 4], [0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0])
    graph("det", [1, 3, 32, 64], [1, 1, 16, 32],
          [int(3 < x < 27 and 4 < y < 11) for y in range(16) for x in range(32)])
    # An irregular, shrunken DB text kernel, not a four-corner contour.
    graph("irregular", [1, 3, 32, 64], [1, 1, 32, 64],
          [int((x - 32) ** 2 + 16 * (y - 16) ** 2 <= 20 ** 2)
           for y in range(32) for x in range(64)])
    (directory / "dictionary.txt").write_bytes("Я\r\nA\r\n".encode("utf-8-sig"))
    sys.exit(subprocess.run(sys.argv[1:], cwd=folder).returncode)
