"""Optional isolated benchmark. Requires NumPy, CuPy and ONNX Runtime."""
import json
import time
import statistics as stats
import numpy as np


def measure(call, repeats=9):
    times = []
    for _ in range(repeats):
        t = time.perf_counter()
        call()
        times.append((time.perf_counter() - t) * 1000)
    return dict(median_ms=stats.median(times), p95_ms=float(np.percentile(times, 95)))


def cuda():
    import cupy as cp
    shape = (1080, 1920, 4)
    size = int(np.prod(shape))
    stream = cp.cuda.Stream(non_blocking=True)
    device = cp.empty(shape, dtype=cp.uint8)
    result = dict(device=cp.cuda.runtime.getDeviceProperties(0)["name"].decode(),
                  bytes_per_direction=size)
    for kind in ["pageable", "pinned"]:
        buf = cp.cuda.alloc_pinned_memory(size) if kind == "pinned" else None
        host = np.ndarray(shape, dtype=np.uint8, buffer=buf)
        host.fill(17)
        def upload():
            device.set(host, stream=stream)
            stream.synchronize()
        def download():
            device.get(out=host, stream=stream, blocking=False)
            stream.synchronize()
        upload()
        host.fill(0)
        download()
        assert (host == 17).all()
        result[kind] = dict(upload=measure(upload), download=measure(download))
    for count in [1, 2]:
        streams = [cp.cuda.Stream(non_blocking=True) for _ in range(count)]
        buffers = [cp.empty_like(device) for _ in streams]
        targets = [np.ndarray(shape, dtype=np.uint8, buffer=cp.cuda.alloc_pinned_memory(size))
                   for _ in streams]
        def process():
            for frame in range(12):
                i = frame % count
                s = streams[i]
                s.synchronize()
                if frame >= count:
                    assert targets[i][0,0,0] == 17 + frame - count
                with s:
                    buffers[i].set(host, stream=s)
                    buffers[i] += np.uint8(frame)
                    buffers[i].get(out=targets[i], stream=s, blocking=False)
            for i,s in enumerate(streams):
                s.synchronize()
                assert targets[i][-1,-1,-1] == 17 + 12 - count + i
        process()
        result[str(count) + "_streams_12_frames"] = measure(process)
    return result


def inference():
    import onnxruntime as ort
    import onnx.helper as h
    from onnx import TensorProto as T
    shape = [512, 512]
    def tensor(name):
        return h.make_tensor_value_info(name, T.FLOAT, shape)
    graph = h.make_graph([h.make_node("MatMul", ["x","x"], ["y"])],
                         "synthetic", [tensor("x")], [tensor("y")])
    model = h.make_model(graph, opset_imports=[h.make_opsetid("", 17)], ir_version=9)
    data = model.SerializeToString()
    x = np.random.default_rng(1).random(shape, dtype=np.float32)
    expected = x @ x
    out = {}
    for provider, threads in [("CPUExecutionProvider",1), ("CPUExecutionProvider",2),
                              ("CPUExecutionProvider",4), ("CUDAExecutionProvider",1)]:
        key = provider + str(threads)
        opts = ort.SessionOptions()
        opts.intra_op_num_threads = threads
        t = time.perf_counter()
        session = ort.InferenceSession(data, opts, providers=[provider])
        if session.get_providers()[0] != provider:
            out[key] = "unavailable"
            continue
        load = (time.perf_counter() - t)*1000
        def run():
            return session.run(None, {"x":x})[0]
        t = time.perf_counter()
        y = run()
        cold = (time.perf_counter() - t)*1000
        np.testing.assert_allclose(expected, y, rtol=0.002)
        out[key] = dict(load_ms=load, cold_ms=cold, warm=measure(run))
        if provider.startswith("CUDA"):
            binding = session.io_binding()
            value = ort.OrtValue.ortvalue_from_numpy(x, "cuda", 0)
            binding.bind_ortvalue_input("x", value)
            binding.bind_output("y", "cuda", 0)
            def bound():
                session.run_with_iobinding(binding)
                binding.synchronize_outputs()
            bound()
            assert value.device_name() == binding.get_outputs()[0].device_name() == "cuda"
            np.testing.assert_allclose(binding.copy_outputs_to_cpu()[0], expected, rtol=0.002)
            out[key]["bound"] = measure(bound)
            out[key]["avoided_host_bytes"] = x.nbytes + y.nbytes
    return out


if __name__ == "__main__":
    for probe in [cuda, inference]:
        print(json.dumps({probe.__name__:probe()}), flush=True)
