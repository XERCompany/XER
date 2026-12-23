// Shared ONNX Runtime sessions. Existing Load callers keep their runtime
// configuration. LoadWithOptions selects a provider for just one model.
// Windows delay-loaded libraries are probed before using the ORT C API.
//
// Unlike the detection-only session this one is model-shape agnostic:
// every declared input name is captured at Load, Run() feeds named
// f32 tensors of arbitrary dims and returns every f32 output as a
// borrowed TensorView. Thread-hostile like the runtimes it wraps:
// one Session per thread, no shared state (the lab serializes its
// cached sessions behind a mutex).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace XER::AI::Onnx {

// One model input to feed: `name` matches a declared graph input —
// an EMPTY name binds by position (i-th provided input -> i-th
// declared input), which is what single-image models want. `dims`
// are the tensor shape fed this run; `data` is `dims`-sized f32.
// `data_i64` is the optional INT64 variant for models that declare
// integer graph inputs (e.g. silero-vad's scalar `sr`) — set it
// INSTEAD of `data`; when both are non-null the int64 buffer wins.
struct Input {
    std::string name;
    std::vector<std::int64_t> dims;
    const float* data = nullptr;
    const std::int64_t* data_i64 = nullptr;
};

// One f32 output tensor, borrowed from the session (valid until the
// next Run call on that session). Zero-element outputs have null data.
struct TensorView {
    std::string name;
    std::vector<std::int64_t> dims;
    const float* data = nullptr;
    std::size_t ElementCount() const {
        std::size_t n = 1;
        for (const std::int64_t d : dims) {
            n *= d > 0 ? static_cast<std::size_t>(d) : 0;
        }
        return n;
    }
};

// One row of the backend matrix — same shape as find_object's.
struct BackendInfo {
    const char* id;   // "onnxruntime"
    bool linked = false;
    bool loadable = false;
    std::string detail;
};

// Full backend matrix. Cheap; probes
// LoadLibrary once and caches the verdict.
std::vector<BackendInfo> Backends();
std::string BackendReport();
// First loadable backend id ("onnxruntime" preferred), "" when none.
std::string ActiveBackendId();

// Reads the ONNX protobuf header (no runtime needed) and returns the
// square edge H (== W) of the first rank-4 [N,C,H,W] graph input whose
// H/W are static ints — 0 when the file cannot be parsed or every
// input dim is symbolic. Shared by callers whose models declare a
// fixed square input (BiRefNet/EfficientSAM 1024, detectors 384/640).
int ProbeInputSquare(const std::string& utf8_path);

enum class Provider { Auto, Cuda, DirectML, Cpu };

struct ProviderOptions {
    Provider provider = Provider::Auto;  // CUDA, then DirectML
    int device_id = 0;
    // Allow unsupported nodes on CPU and retry session creation on CPU.
    bool allow_cpu_fallback = true;
    // Reuse a per-session ORT binding. TensorView results stay host-readable.
    bool io_binding = false;
};

struct ProviderReport {
    // Empty until a session is created. This is the configured primary EP,
    // not a claim that every graph node was assigned to the GPU.
    std::string selected;
    std::vector<std::string> failures;
};

class Session {
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&&) noexcept;
    Session& operator=(Session&&) noexcept;

    // Loads `utf8_model_path` on `backend` ("" = first loadable, ORT
    // preferred). Returns false with error_out set when no backend is
    // loadable, the model file is missing/unreadable, or the runtime
    // rejects it.
    bool Load(const std::string& utf8_model_path,
              const std::string& backend = "",
              std::string* error_out = nullptr);
    // Never changes process-wide environment variables. Each retry creates
    // fresh ORT options so a failed provider cannot affect another attempt.
    bool LoadWithOptions(const std::string& utf8_model_path, const ProviderOptions& options,
                         std::string* error_out = nullptr);
    const ProviderReport& Providers() const;
    bool IsLoaded() const;
    const std::string& BackendId() const;  // "" until Load succeeds

    const std::vector<std::string>& InputNames() const;
    const std::vector<std::string>& OutputNames() const;
    std::size_t OutputCount() const;
    // Declared dims for input `index` (dynamic/symbolic dims <= 0);
    // empty vector when unloaded or out of range. Best-effort on the
    // declared input shapes portably.
    std::vector<std::int64_t> InputDims(std::size_t index) const;

    // Runs the model. `inputs` bind by name (empty name = positional).
    // Every output f32 tensor lands in `outs_out` as a borrowed view,
    // valid until the next Run on this session. False with error_out
    // on a runtime failure or non-f32-only outputs.
    bool Run(const std::vector<Input>& inputs,
             std::vector<TensorView>* outs_out,
             std::string* error_out = nullptr);

    // Request just one named float32 output, for example decoder logits
    // without its cache tensors. The view has the same lifetime as in Run.
    bool RunOutput(const std::vector<Input>& inputs, std::string_view name,
                   TensorView* output, std::string* error_out = nullptr);

private:
    bool LoadImpl(const std::string& path, const std::string& backend,
                  const ProviderOptions* options, std::string* error_out);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::AI::Onnx
