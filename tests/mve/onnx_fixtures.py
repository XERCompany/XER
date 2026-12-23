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


def field32(number, value):
    # Fixed32 wire type 5, used by the SentencePiece piece scores.
    return varint((number << 3) | 5) + struct.pack("<f", value)


def tensor_info(name, dims, dtype=1):
    shape = b"".join(field(1, field(1 if isinstance(n, int) else 2, n)) for n in dims)
    tensor = field(1, dtype) + field(2, shape)
    return field(1, name) + field(2, field(1, tensor))


def graph(name, dims, output=None, scores=None, output_name=b"Y", dtype=1):
    # Exercise the actual EP with Relu. For detector/CTC post-processing tests
    # a fixed initializer supplies known logits, but input dimensions are checked.
    node = field(1, b"X" if scores is None else b"scores") + field(2, output_name)
    node += field(4, b"Relu" if scores is None else b"Identity")
    body = field(1, node) + field(2, b"test")
    if scores is not None:
        init = b"".join(field(1, n) for n in output) + field(2, 1) + field(8, b"scores")
        body += field(5, init + field(9, struct.pack(f"<{len(scores)}f", *scores)))
    body += field(11, tensor_info(b"X", dims, dtype)) + field(12, tensor_info(output_name, output or dims, dtype))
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


def clip_models():
    # Byte IDs are their original byte values. Final bytes add 256.
    extra = iter(range(256, 324))
    alphabet = [chr(i if 33 <= i <= 126 or 161 <= i <= 172 or 174 <= i <= 255 else next(extra))
                for i in range(256)]
    pieces = alphabet + [c + "</w>" for c in alphabet]
    pieces += ["do", "dog</w>", "ca", "cat</w>", "<|startoftext|>", "<|endoftext|>"]
    vocab = {piece: i for i, piece in enumerate(pieces)}
    (directory / "clip.json").write_text(json.dumps(vocab), encoding="utf-8")
    (directory / "merges.txt").write_bytes(b"#version: 0.2\r\nd o\r\ndo g</w>\r\nc a\r\nca t</w>\r\n")
    (directory / "bad.txt").write_bytes(b"d o\nd o\n")

    def save(name, body):
        model = field(1, 7) + field(7, body) + field(8, field(2, 13))
        (directory / (name + ".onnx")).write_bytes(model)

    # Average RGB channels so a centered red patch maps to the dog label.
    pool = field(1, b"pixel_values") + field(2, b"avg") + field(4, b"GlobalAveragePool")
    flat = field(1, b"avg") + field(2, b"image_embeds") + field(4, b"Flatten")
    body = field(1, pool) + field(1, flat) + field(2, b"vision")
    body += field(11, tensor_info(b"pixel_values", [1, 3, 2, 2]))
    save("vision", body + field(12, tensor_info(b"image_embeds", [1, 3])))
    body = field(1, pool) + field(1, flat) + field(2, b"batch")
    body += field(11, tensor_info(b"pixel_values", [b"N", 3, 2, 2]))
    save("batch", body + field(12, tensor_info(b"image_embeds", [b"N", 3])))
    graph("wrong_width", [1, 3, 2, 2], [1, 2], [1, 0], b"image_embeds")

    for masked in (True, False):
        batch = b"batch" if masked else 1
        dims = [batch, 8 if masked else b"length"]
        table = [0.] * (3 * len(vocab))
        table[3 * vocab["dog</w>"]] = 3.
        table[3 * vocab["cat</w>"] + 1] = 4.
        body = b""
        if masked:
            # BOS and EOS cancel only if the padding positions are masked.
            table[-4], table[-1] = 1., -1.
            mul = field(1, b"input_ids") + field(1, b"attention_mask") + field(2, b"ids") + field(4, b"Mul")
            body += field(1, mul)
        gather = field(1, b"table") + field(1, b"ids" if masked else b"input_ids")
        gather += field(2, b"rows") + field(4, b"Gather")
        reduce = field(1, b"rows") + field(1, b"axis") + field(2, b"text_embeds") + field(4, b"ReduceSum")
        reduce += field(5, field(1, b"keepdims") + field(3, 0) + field(20, 2))
        body += field(1, gather) + field(1, reduce) + field(2, b"text")
        init = field(1, len(vocab)) + field(1, 3) + field(2, 1) + field(8, b"table")
        body += field(5, init + field(9, struct.pack(f"<{len(table)}f", *table)))
        body += field(5, field(1, 1) + field(2, 7) + field(8, b"axis") + field(9, struct.pack("<q", 1)))
        if masked:
            body += field(11, tensor_info(b"attention_mask", dims, 7))
        body += field(11, tensor_info(b"input_ids", dims, 7))
        body += field(12, tensor_info(b"text_embeds", [batch, 3]))
        save("masked" if masked else "unmasked", body)


def sentencepiece_models():
    # A tiny XLM-R-style vocabulary: Cyrillic "кошка" merges to one piece,
    # Latin "cat"/"dog" to two. Scores decrease along the training merge
    # order, so the highest score merges first.
    CONTROL, UNKNOWN, NORMAL = 3, 2, 1
    pieces = [
        ("<s>", 0.0, CONTROL), ("<pad>", 0.0, CONTROL), ("</s>", 0.0, CONTROL),
        ("<unk>", 0.0, UNKNOWN),
        ("▁", -0.1, NORMAL),
        ("к", -0.1, NORMAL), ("о", -0.1, NORMAL), ("ш", -0.1, NORMAL),
        ("а", -0.1, NORMAL),  # Cyrillic а U+0430
        ("c", -0.1, NORMAL), ("a", -0.1, NORMAL), ("t", -0.1, NORMAL),
        ("d", -0.1, NORMAL), ("o", -0.1, NORMAL), ("g", -0.1, NORMAL),  # Latin
        ("▁к", -1.0, NORMAL), ("ка", -2.0, NORMAL), ("шка", -3.0, NORMAL),
        ("ошка", -4.0, NORMAL), ("▁кошка", -5.0, NORMAL),
        ("ca", -1.5, NORMAL), ("cat", -2.5, NORMAL),
        ("do", -1.5, NORMAL), ("dog", -2.5, NORMAL),
    ]

    def entry(piece, score, kind):
        body = field(1, piece.encode("utf-8")) + field32(2, score) + field(3, kind)
        return field(1, body)

    def write(name, model_type):
        trainer = field(3, model_type) + field(40, 3) + field(41, 0) + field(42, 2) + field(43, 1)
        normalizer = field(3, 1) + field(4, 1) + field(5, 1)
        model = b"".join(entry(*p) for p in pieces) + field(2, trainer) + field(3, normalizer)
        (directory / name).write_bytes(model)

    write("sp.model", 2)       # BPE
    write("unigram.model", 1)  # rejected: only BPE is supported
    (directory / "corrupt.model").write_bytes(b"\x0a\x05abc")

    # BERT WordPiece vocabulary: line numbers are token IDs.
    words = ["[PAD]", "[UNK]", "[CLS]", "[SEP]", "red", "car", "blue", "cat",
             "dog", "play", "##ing", "."]
    (directory / "wordpiece.txt").write_text("\n".join(words) + "\n", encoding="utf-8")

    # Tiny Grounding DINO: two query slots over a 16-token context. Query 0
    # responds to the cat token, query 1 to the dog token, everything else
    # stays below any reasonable threshold. Boxes are fixed constants.
    vocab_n, queries, ctx = len(words), 2, 16
    # Query-major table {1, queries, vocab}: a Gather over axis 2 with rank-1
    # indices yields {1, queries, ctx} memory in exactly the row-major order
    # real Grounding DINO exports emit — no Transpose node required.
    table = [-5.0] * (vocab_n * queries)
    table[7], table[vocab_n + 7] = 10.0, -10.0    # cat: query 0 hot, query 1 cold
    table[8], table[vocab_n + 8] = -10.0, 10.0    # dog: inverse
    boxes = [0.5, 0.5, 0.4, 0.4, 0.25, 0.25, 0.2, 0.2]
    shape16 = field(1, 1) + field(2, 7) + field(8, b"shape16")
    shape16 += field(9, struct.pack("<q", ctx))
    axis2 = field(1, b"axis") + field(3, 2) + field(20, 2)  # INT
    reshape = field(1, b"input_ids") + field(1, b"shape16") + field(2, b"flat_ids") + field(4, b"Reshape")
    gather = field(1, b"gtable") + field(1, b"flat_ids") + field(2, b"pred_logits") + field(4, b"Gather") + field(5, axis2)
    ident = field(1, b"gboxes") + field(2, b"pred_boxes") + field(4, b"Identity")
    body = field(1, reshape) + field(1, gather) + field(1, ident) + field(2, b"gdino")
    init = field(1, 1) + field(1, queries) + field(1, vocab_n) + field(2, 1) + field(8, b"gtable")
    body += field(5, init + field(9, struct.pack(f"<{len(table)}f", *table)))
    body += field(5, shape16)
    init = field(1, 1) + field(1, queries) + field(1, 4) + field(2, 1) + field(8, b"gboxes")
    body += field(5, init + field(9, struct.pack(f"<{len(boxes)}f", *boxes)))
    body += field(11, tensor_info(b"pixel_values", [1, 3, 2, 2]))
    body += field(11, tensor_info(b"input_ids", [1, ctx], 7))
    body += field(11, tensor_info(b"attention_mask", [1, ctx], 7))
    body += field(12, tensor_info(b"pred_logits", [1, queries, ctx]))
    body += field(12, tensor_info(b"pred_boxes", [1, queries, 4]))
    (directory / "gdino.onnx").write_bytes(field(1, 7) + field(7, body) + field(8, field(2, 13)))

    # The text encoder mirrors masked.onnx: gather per-ID rows and sum over
    # the context. Control and whitespace rows are zero, so only real pieces
    # contribute and neither padding nor BOS/EOS need cancellation.
    width = 3
    table = [0.0] * (len(pieces) * width)
    table[19 * width] = 3.0       # ▁кошка -> [3,0,0]
    table[21 * width + 1] = 4.0   # cat -> [0,4,0]
    table[23 * width + 2] = 5.0   # dog -> [0,0,5]
    dims = [b"batch", 16]
    mul = field(1, b"input_ids") + field(1, b"attention_mask") + field(2, b"ids") + field(4, b"Mul")
    gather = field(1, b"table") + field(1, b"ids") + field(2, b"rows") + field(4, b"Gather")
    reduce = field(1, b"rows") + field(1, b"axis") + field(2, b"text_embeds") + field(4, b"ReduceSum")
    reduce += field(5, field(1, b"keepdims") + field(3, 0) + field(20, 2))
    body = field(1, mul) + field(1, gather) + field(1, reduce) + field(2, b"sp_text")
    init = field(1, len(pieces)) + field(1, width) + field(2, 1) + field(8, b"table")
    body += field(5, init + field(9, struct.pack(f"<{len(table)}f", *table)))
    body += field(5, field(1, 1) + field(2, 7) + field(8, b"axis") + field(9, struct.pack("<q", 1)))
    body += field(11, tensor_info(b"attention_mask", dims, 7))
    body += field(11, tensor_info(b"input_ids", dims, 7))
    body += field(12, tensor_info(b"text_embeds", [b"batch", width]))
    (directory / "sp_text.onnx").write_bytes(field(1, 7) + field(7, body) + field(8, field(2, 13)))


with tempfile.TemporaryDirectory() as folder:
    directory = Path(folder)
    caption_models()
    clip_models()
    sentencepiece_models()
    graph("allow", [1, 3, 4, 4], [1, 2], [2, 0], b"logits")
    graph("block", [1, 3, 4, 4], [1, 2], [-1000, 1000], b"logits")
    graph("tie", [1, 3, 4, 4], [1, 2], [0, 0], b"logits")
    graph("bad_logits", [1, 3, 4, 4], [1, 3], [0, 0, 0], b"logits")
    graph("nan_logits", [1, 3, 4, 4], [1, 2], [0, float("nan")], b"logits")
    graph("relu", [1, 3, 2, 2])
    graph("half", [1, 3, 2, 2], dtype=10)
    # Symmetric INT8 Q/DQ with float inputs and outputs.
    nodes = b""
    for op, x, y in [(b"QuantizeLinear", b"X", b"q"), (b"DequantizeLinear", b"q", b"Y")]:
        node = field(1, x) + field(1, b"scale") + field(1, b"zero") + field(2, y) + field(4, op)
        nodes += field(1, node)
    nodes += field(2, b"int8")
    nodes += field(5, field(2, 1) + field(8, b"scale") + field(9, struct.pack("<f", 0.25)))
    nodes += field(5, field(2, 3) + field(8, b"zero") + field(9, bytes([0])))
    nodes += field(11, tensor_info(b"X", [1, 3, 2, 2])) + field(12, tensor_info(b"Y", [1, 3, 2, 2]))
    (directory / "int8.onnx").write_bytes(field(1, 7) + field(7, nodes) + field(8, field(2, 13)))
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
