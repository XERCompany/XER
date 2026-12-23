// Implementation of onnx_session.h — the dual-backend ONNX session
// shared by find_object (detection) and the video-editor lab ops
// (matting / promptable segmentation). The delay-load probe story is
// identical to find_object's: EVERY code path that can reach a
// backend symbol first passes through ProbeDlls(), which
// LoadLibrary's the configured runtime-DLL list — a first call into a
// missing DLL hard-kills the process under MSYS2 (the uncatchable GNU
// delay-load helper), so the probe must run first.
//
// Backend defines: this TU ships inside the AIFindObject module,
// which injects XER_AI_FO_* defines — map them onto the generic
// XER_AI_ONNX_* names so a future standalone target can inject the
// new names directly.
#if !defined(XER_AI_ONNX_ONNXRUNTIME) && defined(XER_AI_FO_ONNXRUNTIME)
#define XER_AI_ONNX_ONNXRUNTIME 1
#endif
#if !defined(XER_AI_ONNX_ORT_DLLS) && defined(XER_AI_FO_ORT_DLLS)
#define XER_AI_ONNX_ORT_DLLS XER_AI_FO_ORT_DLLS
#endif

#include "onnx_session.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#if defined(XER_AI_ONNX_ONNXRUNTIME)
#include <onnxruntime_c_api.h>
#if __has_include(<onnxruntime_cxx_api.h>) && ORT_API_VERSION >= 16
// Use ORT's portable half conversion without resolving delay-loaded symbols
// during static initialization.
#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#undef ORT_API_MANUAL_INIT
#define XER_ORT_FP16 1
#endif
#if defined(_WIN32) && ORT_API_VERSION >= 12 && __has_include(<dml_provider_factory.h>) && __has_include(<DirectML.h>)
#include <dml_provider_factory.h>
#define XER_ORT_DIRECTML 1
#endif
#endif


namespace XER::AI::Onnx {
namespace {

// ---- runtime-DLL probes ----------------------------------------------

// '|'-separated delay-load target names resolved at configure time by
// xer_collect_delayload_dlls() and injected as compile defines.
#ifndef XER_AI_ONNX_ORT_DLLS
#define XER_AI_ONNX_ORT_DLLS ""
#endif

#if defined(_WIN32)
// UTF-8 -> wide path for the Win32/ORT APIs. std::filesystem::path
// char-ctor converts via the ANSI codepage on Windows, which would
// mangle non-ASCII model paths — all XER paths are UTF-8.
std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                        utf8.data(),
                                        static_cast<int>(utf8.size()),
                                        nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
                          static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

// Returns "" when every listed module loaded, else the first failing
// name. Loaded modules stay resident on purpose.
std::string ProbeDlls(const std::string& names) {
    std::size_t pos = 0;
    while (true) {
        const std::size_t bar = names.find('|', pos);
        const std::string name =
            names.substr(pos, bar == std::string::npos
                                  ? std::string::npos
                                  : bar - pos);
        if (!name.empty()) {
            const std::wstring wname(name.begin(), name.end());
            if (::LoadLibraryW(wname.c_str()) == nullptr) {
                return name;
            }
        }
        if (bar == std::string::npos) break;
        pos = bar + 1;
    }
    return {};
}
#endif

std::filesystem::path ModelPath(const std::string& utf8) {
#if defined(_WIN32)
    return Utf8ToWide(utf8);
#else
    return utf8;
#endif
}

// ---- ONNX model header probe -------------------------------------------
//
// Minimal protobuf-wire walk of the .onnx header to recover the
// declared input shape: ModelProto.graph (field 7) ->
// GraphProto.input (field 11) -> ValueInfoProto.type.tensor_type.shape
// -> dim_value entries. ORT reports symbolic dims as unusable
// values, so the session uses this probe instead.

bool PbReadVarint(const std::uint8_t*& p, const std::uint8_t* end,
                  std::uint64_t* out) {
    std::uint64_t v = 0;
    int shift = 0;
    while (p < end && shift < 64) {
        const std::uint8_t b = *p++;
        v |= static_cast<std::uint64_t>(b & 0x7f) << shift;
        if ((b & 0x80) == 0) {
            *out = v;
            return true;
        }
        shift += 7;
    }
    return false;
}

// Iterates top-level fields of a protobuf message [b,e). cb(field_no,
// wire_type, payload_ptr, payload_len) — wire_type 0 payloads are the
// varint bytes themselves (not a sub-message); callers re-decode.
template <typename F>
void PbForEachField(const std::uint8_t* b, const std::uint8_t* e,
                    F&& cb) {
    const std::uint8_t* p = b;
    while (p < e) {
        std::uint64_t key = 0;
        if (!PbReadVarint(p, e, &key)) return;
        const int field = static_cast<int>(key >> 3);
        const int wt = static_cast<int>(key & 7);
        if (wt == 0) {
            const std::uint8_t* start = p;
            std::uint64_t v = 0;
            if (!PbReadVarint(p, e, &v)) return;
            cb(field, wt, start, p - start);
        } else if (wt == 1) {
            if (e - p < 8) return;
            cb(field, wt, p, 8);
            p += 8;
        } else if (wt == 2) {
            std::uint64_t len = 0;
            if (!PbReadVarint(p, e, &len) ||
                len > static_cast<std::uint64_t>(e - p)) {
                return;
            }
            cb(field, wt, p, static_cast<std::size_t>(len));
            p += len;
        } else if (wt == 5) {
            if (e - p < 4) return;
            cb(field, wt, p, 4);
            p += 4;
        } else {
            return;   // groups/wire types we do not meet in ONNX
        }
    }
}

// Parses a TensorShapeProto into dim ints; -1 marks a symbolic/
// dynamic dim. shape = TensorShapeProto message bytes.
std::vector<std::int64_t> PbParseShape(const std::uint8_t* b,
                                       const std::uint8_t* e) {
    std::vector<std::int64_t> dims;
    PbForEachField(b, e, [&](int field, int wt, const std::uint8_t* d,
                             std::size_t len) {
        if (field != 1 || wt != 2) return;   // dim
        std::int64_t dim = -1;
        PbForEachField(d, d + len,
                       [&](int df, int dwt, const std::uint8_t* dd,
                           std::size_t dlen) {
                           if (df == 1 && dwt == 0) {   // dim_value
                               const std::uint8_t* q = dd;
                               std::uint64_t v = 0;
                               if (PbReadVarint(q, dd + dlen, &v)) {
                                   dim = static_cast<std::int64_t>(v);
                               }
                           }
                       });
        dims.push_back(dim);
    });
    return dims;
}

// value_info -> (dims vector) via ValueInfoProto.type (2) ->
// TypeProto.tensor_type (1) -> Tensor.shape (2).
std::vector<std::int64_t> PbValueInfoDims(const std::uint8_t* b,
                                          const std::uint8_t* e) {
    std::vector<std::int64_t> dims;
    PbForEachField(b, e, [&](int field, int wt, const std::uint8_t* d,
                             std::size_t len) {
        if (field != 2 || wt != 2) return;   // type
        PbForEachField(d, d + len,
                       [&](int tf, int twt, const std::uint8_t* td,
                           std::size_t tlen) {
                           if (tf != 1 || twt != 2) return;  // tensor_type
                           PbForEachField(
                               td, td + tlen,
                               [&](int ef, int ewt, const std::uint8_t* ed,
                                   std::size_t elen) {
                                   if (ef == 2 && ewt == 2) {   // shape
                                       dims = PbParseShape(ed, ed + elen);
                                   }
                               });
                       });
    });
    return dims;
}

// ---- backend sessions ---------------------------------------------------

// One loaded model on one backend. Run() takes named f32 input
// tensors and fills `outs_out` with the requested f32 output tensors
// (borrowed — valid until the next Run or destruction).
struct SessionImpl {
    virtual ~SessionImpl() = default;
    virtual bool Run(const std::vector<Input>& inputs,
                     std::vector<TensorView>* outs_out,
                     std::string* error_out, size_t first, size_t count_out) = 0;
    std::vector<std::string> input_names;
    std::vector<std::vector<std::int64_t>> input_dims;
    std::vector<std::string> output_names;
};

// Resolves the binding for Run(): the i-th provided input takes the
// declared name at position i when its `name` is empty. Returns the
// resolved names (same order as `inputs`) or false with an error when
// a name cannot be resolved.
[[maybe_unused]] bool ResolveInputNames(const SessionImpl& s,
                       const std::vector<Input>& inputs,
                       std::vector<std::string>* resolved,
                       std::string* error_out) {
    resolved->clear();
    resolved->reserve(inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (!inputs[i].name.empty()) {
            resolved->push_back(inputs[i].name);
        } else if (i < s.input_names.size()) {
            resolved->push_back(s.input_names[i]);
        } else {
            if (error_out) {
                *error_out =
                    "input " + std::to_string(i) +
                    " has no name and the session cannot position-bind";
            }
            return false;
        }
    }
    return true;
}

#if defined(XER_AI_ONNX_ONNXRUNTIME)
// NOTE: the wrapper is named OrtSessionImpl — calling it OrtSession
// would shadow the real ::OrtSession C type inside its own scope
// (injected-class-name), turning `OrtSession* session` into a pointer
// to the wrapper and breaking every api->*Session* call.
struct OrtSessionImpl final : SessionImpl {
    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    OrtSession* session = nullptr;
    OrtSessionOptions* opts = nullptr;
    OrtAllocator* alloc = nullptr;
    OrtMemoryInfo* meminfo = nullptr;
    std::vector<const char*> output_name_ptrs;
    std::vector<OrtValue*> outputs;
    OrtIoBinding* binding = nullptr;
#if defined(XER_ORT_FP16)
    std::vector<std::string> half_names;
    std::vector<std::vector<Ort::Float16_t>> half_inputs;
    std::vector<std::vector<float>> promoted;
#endif
    std::vector<char*> owned_names;
    ~OrtSessionImpl() override {
        if (api == nullptr) return;
        if (binding) api->ReleaseIoBinding(binding);
        for (OrtValue* v : outputs) api->ReleaseValue(v);
        for (char* p : owned_names) alloc->Free(alloc, p);
        if (meminfo) api->ReleaseMemoryInfo(meminfo);
        if (session) api->ReleaseSession(session);
        if (opts) api->ReleaseSessionOptions(opts);
        if (env) api->ReleaseEnv(env);
    }
    // Keep ORT status text alive for the caller.
    std::string Check(OrtStatus* st, const char* what,
                      std::string* error_out) {
        if (st == nullptr) return {};
        std::string msg =
            std::string(what) + ": " + api->GetErrorMessage(st);
        api->ReleaseStatus(st);
        if (error_out && error_out->empty()) *error_out = msg;
        return msg;
    }

    bool RunBound(const std::vector<const char*>& names, const std::vector<OrtValue*>& values,
                  size_t first, size_t count, std::string* error) {
        struct Clear {
            const OrtApi* api;
            OrtIoBinding* binding;
            ~Clear() {
                api->ClearBoundInputs(binding);
                api->ClearBoundOutputs(binding);
            }
        } clear{api, binding};
        for (size_t i = 0; i < names.size(); ++i)
            if (!Check(api->BindInput(binding, names[i], values[i]), "BindInput", error).empty()) return false;
        for (size_t i = first; i < first + count; ++i)
            if (!Check(api->BindOutputToDevice(binding, output_name_ptrs[i], meminfo),
                       "BindOutputToDevice", error).empty()) return false;
#if ORT_API_VERSION >= 10
        if (!Check(api->SynchronizeBoundInputs(binding), "SynchronizeBoundInputs", error).empty()) return false;
#endif
        if (!Check(api->RunWithBinding(session, nullptr, binding), "RunWithBinding", error).empty()) return false;
#if ORT_API_VERSION >= 10
        if (!Check(api->SynchronizeBoundOutputs(binding), "SynchronizeBoundOutputs", error).empty()) return false;
#endif
        OrtValue** bound = nullptr;
        size_t n = 0;
        if (!Check(api->GetBoundOutputValues(binding, alloc, &bound, &n), "GetBoundOutputValues", error).empty())
            return false;
        if (bound) {
            outputs.assign(bound, bound + n);
            alloc->Free(alloc, bound);
        }
        if (!bound || n != count) {
            if (error) *error = "unexpected bound output count";
            return false;
        }
        return true;
    }

    bool Run(const std::vector<Input>& inputs,
             std::vector<TensorView>* outs_out,
             std::string* error_out, size_t first, size_t count_out) override {
        if (inputs.empty()) {
            if (error_out) *error_out = "Run called with no inputs";
            return false;
        }
        std::vector<std::string> resolved;
        if (!ResolveInputNames(*this, inputs, &resolved, error_out)) {
            return false;
        }
        std::vector<const char*> in_name_ptrs(inputs.size());
        std::vector<OrtValue*> in_vals(inputs.size(), nullptr);
#if defined(XER_ORT_FP16)
        half_inputs.resize(inputs.size());
        promoted.resize(count_out);
#endif
        const auto release_inputs = [&] {
            for (OrtValue* v : in_vals) {
                if (v != nullptr) api->ReleaseValue(v);
            }
        };
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            const Input& in = inputs[i];
            std::size_t count = 1;
            for (const std::int64_t d : in.dims) {
                // Zero-size dims bind as EMPTY tensors — legal ONNX
                // (SAM's decoder contract feeds empty input_points /
                // input_boxes for the prompt kind not in use).
                if (d < 0) {
                    if (error_out) {
                        *error_out = "input '" + resolved[i] +
                                     "' has a negative dim";
                    }
                    release_inputs();
                    return false;
                }
                const size_t bytes = in.data_i64 ? sizeof(std::int64_t) : sizeof(float);
                if (count && static_cast<std::uint64_t>(d) >
                                 std::numeric_limits<size_t>::max() / bytes / count) {
                    if (error_out) *error_out = "input tensor too large: " + resolved[i];
                    release_inputs();
                    return false;
                }
                count *= static_cast<std::size_t>(d);
            }
            if (in.data == nullptr && in.data_i64 == nullptr) {
                if (error_out) {
                    *error_out =
                        "input '" + resolved[i] + "' has null data";
                }
                release_inputs();
                return false;
            }
            in_name_ptrs[i] = resolved[i].c_str();
            // INT64 inputs (silero's scalar `sr`, tokenized ids)
            // take the integer binding; everything else is f32.
            const bool i64 = in.data_i64 != nullptr;
            void* tensor_data =
                i64 ? static_cast<void*>(
                          const_cast<std::int64_t*>(in.data_i64))
                    : static_cast<void*>(
                          const_cast<float*>(in.data));
            auto type = i64 ? ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64 : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
            size_t bytes = (i64 ? sizeof(std::int64_t) : sizeof(float)) * count;
#if defined(XER_ORT_FP16)
            if (!i64 && std::find(half_names.begin(), half_names.end(), resolved[i]) != half_names.end()) {
                auto& half = half_inputs[i];
                half.resize(std::max(count, size_t{1}));
                for (size_t j = 0; j < count; ++j) half[j] = Ort::Float16_t(in.data[j]);
                tensor_data = half.data();
                bytes = sizeof(Ort::Float16_t) * count;
                type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
            }
#endif
            OrtStatus* st = api->CreateTensorWithDataAsOrtValue(meminfo, tensor_data, bytes,
                in.dims.data(), in.dims.size(), type, &in_vals[i]);
            if (!Check(st, "CreateTensorWithDataAsOrtValue", error_out)
                     .empty() ||
                in_vals[i] == nullptr) {
                release_inputs();
                return false;
            }
        }
        for (OrtValue* v : outputs) api->ReleaseValue(v);
        outputs.assign(count_out, nullptr);
        OrtStatus* st = nullptr;
        bool ok = true;
        if (binding) {
            ok = RunBound(in_name_ptrs, in_vals, first, count_out, error_out);
        } else {
            st = api->Run(session, nullptr, in_name_ptrs.data(), in_vals.data(),
                          in_vals.size(), output_name_ptrs.data() + first, count_out, outputs.data());
        }
        release_inputs();
        if (!ok || !Check(st, "Run", error_out).empty()) return false;
        if (outputs.empty() || outputs[0] == nullptr) {
            if (error_out) *error_out = "Run returned no outputs";
            return false;
        }
        outs_out->clear();
        outs_out->reserve(outputs.size());
        for (std::size_t oi = 0; oi < outputs.size(); ++oi) {
            if (outputs[oi] == nullptr) continue;
            OrtTensorTypeAndShapeInfo* info = nullptr;
            st = api->GetTensorTypeAndShape(outputs[oi], &info);
            if (!Check(st, "GetTensorTypeAndShapeInfo", error_out)
                     .empty() ||
                info == nullptr) {
                return false;
            }
            ONNXTensorElementDataType elem =
                ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
            std::size_t ndim = 0;
            TensorView view;
            view.name = output_names[first + oi];
            bool bad = false;
            bad = bad ||
                  !Check(api->GetTensorElementType(info, &elem),
                         "GetTensorElementType", error_out)
                      .empty();
            bad = bad ||
                  !Check(api->GetDimensionsCount(info, &ndim),
                         "GetDimensionsCount", error_out)
                      .empty();
            view.dims.assign(ndim, 0);
            bad = bad ||
                  !Check(api->GetDimensions(info, view.dims.data(),
                                            ndim),
                         "GetDimensions", error_out)
                      .empty();
            api->ReleaseTensorTypeAndShapeInfo(info);
            if (bad) return false;
            if (elem != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT
#if defined(XER_ORT_FP16)
                && elem != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16
#endif
            ) continue;
            // A detector with integrated NMS may legitimately return [0, 6].
            // ORT need not allocate storage for a zero-element tensor.
            if (std::find(view.dims.begin(), view.dims.end(), 0) != view.dims.end()) {
                outs_out->push_back(std::move(view));
                continue;
            }
            void* out_ptr = nullptr;
            st = api->GetTensorMutableData(outputs[oi], &out_ptr);
            if (!Check(st, "GetTensorMutableData", error_out).empty() ||
                out_ptr == nullptr) {
                return false;
            }
            view.data = static_cast<const float*>(out_ptr);
#if defined(XER_ORT_FP16)
            if (elem == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) {
                const auto* half = static_cast<const Ort::Float16_t*>(out_ptr);
                auto& floats = promoted[oi];
                floats.resize(view.ElementCount());
                for (size_t j = 0; j < floats.size(); ++j) floats[j] = half[j].ToFloat();
                view.data = floats.data();
            }
#endif
            outs_out->push_back(std::move(view));
        }
        return !outs_out->empty();
    }
};

// The generic name-based ORT API does not support all providers. Use the
// vendor APIs from the linked runtime so CPU-only builds need no GPU SDK.
bool ConfigureProvider(OrtSessionImpl& s, const ProviderOptions& options, std::string* error) {
    if (options.provider == Provider::Cpu) return true;
#if ORT_API_VERSION >= 12
    const auto* api = s.api;
    const auto failed = [&](OrtStatus* status, const char* name) {
        return !s.Check(status, name, error).empty();
    };
    char** providers = nullptr;
    int count = 0;
    if (failed(api->GetAvailableProviders(&providers, &count), "GetAvailableProviders")) return false;
    const char* name = options.provider == Provider::Cuda ? "CUDAExecutionProvider" : "DmlExecutionProvider";
    bool found = false;
    for (int i = 0; i < count; ++i) found |= std::strcmp(name, providers[i]) == 0;
    if (failed(api->ReleaseAvailableProviders(providers, count), "ReleaseAvailableProviders")) return false;
    if (!found) {
        *error = "provider absent from ONNX Runtime";
        return false;
    }
    if (!options.allow_cpu_fallback) {
#if ORT_API_VERSION >= 16
        if (failed(api->AddSessionConfigEntry(s.opts, "session.disable_cpu_ep_fallback", "1"),
                   "disable_cpu_ep_fallback")) return false;
#else
        *error = "strict GPU mode requires ONNX Runtime 1.16 or later";
        return false;
#endif
    }
    if (options.provider == Provider::Cuda) {
        OrtCUDAProviderOptionsV2* cuda = nullptr;
        if (failed(api->CreateCUDAProviderOptions(&cuda), "CreateCUDAProviderOptions")) return false;
        const std::unique_ptr<OrtCUDAProviderOptionsV2, decltype(api->ReleaseCUDAProviderOptions)>
            owned(cuda, api->ReleaseCUDAProviderOptions);
        const auto device = std::to_string(options.device_id);
        const char* keys[] = {"device_id"};
        const char* values[] = {device.c_str()};
        return !failed(api->UpdateCUDAProviderOptions(cuda, keys, values, 1), "CUDA device") &&
               !failed(api->SessionOptionsAppendExecutionProvider_CUDA_V2(s.opts, cuda), "CUDA registration");
    }
#if defined(XER_ORT_DIRECTML)
    const void* table = nullptr;
    if (failed(api->GetExecutionProviderApi("DML", ORT_API_VERSION, &table), "GetExecutionProviderApi(DML)") ||
        !table) return false;
    const auto* dml = static_cast<const OrtDmlApi*>(table);
    return !failed(api->DisableMemPattern(s.opts), "DisableMemPattern") &&
           !failed(api->SetSessionExecutionMode(s.opts, ORT_SEQUENTIAL), "ORT_SEQUENTIAL") &&
           !failed(dml->SessionOptionsAppendExecutionProvider_DML(s.opts, options.device_id), "DML registration");
#else
    *error = "DirectML requires Windows and the ONNX Runtime DirectML SDK";
    return false;
#endif
#else
    (void)s;
    *error = "accelerated inference requires ONNX Runtime 1.12 or later";
    return false;
#endif
}

std::unique_ptr<SessionImpl> MakeOrtSession(
    const std::string& model_path, const ProviderOptions* options, std::string* error_out) {
    auto s = std::make_unique<OrtSessionImpl>();
    const OrtApiBase* base = OrtGetApiBase();
    if (base == nullptr) {
        if (error_out) *error_out = "OrtGetApiBase returned null";
        return nullptr;
    }
    s->api = base->GetApi(ORT_API_VERSION);
    if (s->api == nullptr) {
        if (error_out) *error_out = "OrtApi unavailable";
        return nullptr;
    }
    const OrtApi* api = s->api;
    OrtStatus* st = api->CreateEnv(ORT_LOGGING_LEVEL_WARNING,
                                   "xer_ai_onnx_session", &s->env);
    if (!s->Check(st, "CreateEnv", error_out).empty() ||
        s->env == nullptr) {
        return nullptr;
    }
    st = api->CreateSessionOptions(&s->opts);
    if (!s->Check(st, "CreateSessionOptions", error_out).empty() ||
        s->opts == nullptr) {
        return nullptr;
    }
    const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    // Non-fatal tuning knobs: route through Check (releases the
    // status) but keep going with runtime defaults when they fail.
    (void)s->Check(api->SetIntraOpNumThreads(
                       s->opts, static_cast<int>(std::min(4u, hw))),
                   "SetIntraOpNumThreads", nullptr);
    (void)s->Check(api->SetSessionGraphOptimizationLevel(
                       s->opts, ORT_ENABLE_ALL),
                   "SetSessionGraphOptimizationLevel", nullptr);
    if (options && !ConfigureProvider(*s, *options, error_out)) return nullptr;
    // Preserve the environment-controlled policy for callers of the older Load API.
#if defined(ORT_API_VERSION) && ORT_API_VERSION >= 16
    if (!options && api->SessionOptionsAppendExecutionProvider != nullptr) {
        std::vector<std::string> eps;
        if (const char* env = std::getenv("XER_ONNX_EP")) {
            std::string cur;
            for (const char* p = env; ; ++p) {
                if (*p == ',' || *p == 0) {
                    if (!cur.empty()) eps.push_back(cur);
                    cur.clear();
                    if (*p == 0) break;
                } else {
                    cur += *p;
                }
            }
        } else {
            eps = {"CUDA", "TensorRT", "OpenVINO"};
        }
        for (const std::string& ep : eps) {
            // No provider options: defaults select device 0 / AUTO.
            (void)s->Check(api->SessionOptionsAppendExecutionProvider(
                               s->opts, ep.c_str(), nullptr, nullptr, 0),
                           "SessionOptionsAppendExecutionProvider", nullptr);
        }
    }
#endif
#if defined(_WIN32)
    const std::wstring wpath = Utf8ToWide(model_path);
    const ORTCHAR_T* session_path = wpath.c_str();
#else
    const ORTCHAR_T* session_path = model_path.c_str();
#endif
    st = api->CreateSession(s->env, session_path, s->opts, &s->session);
    if (!s->Check(st, "CreateSession", error_out).empty() ||
        s->session == nullptr) {
        return nullptr;
    }
    st = api->GetAllocatorWithDefaultOptions(&s->alloc);
    if (!s->Check(st, "GetAllocatorWithDefaultOptions", error_out)
             .empty() ||
        s->alloc == nullptr) {
        return nullptr;
    }
    if (options && options->io_binding &&
        !s->Check(api->CreateIoBinding(s->session, &s->binding), "CreateIoBinding", error_out).empty())
        return nullptr;
    st = api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault,
                                  &s->meminfo);
    if (!s->Check(st, "CreateCpuMemoryInfo", error_out).empty() ||
        s->meminfo == nullptr) {
        return nullptr;
    }
    // ALL input names + declared dims (dynamic dims report <= 0).
    std::size_t n_in = 0, n_out = 0;
    if (!s->Check(api->SessionGetInputCount(s->session, &n_in),
                  "SessionGetInputCount", error_out)
             .empty() ||
        n_in < 1) {
        if (error_out && error_out->empty())
            *error_out = "model has no inputs";
        return nullptr;
    }
    for (std::size_t i = 0; i < n_in; ++i) {
        char* name = nullptr;
        st = api->SessionGetInputName(s->session, i, s->alloc, &name);
        if (!s->Check(st, "SessionGetInputName", error_out).empty() ||
            name == nullptr) {
            return nullptr;
        }
        s->input_names.emplace_back(name);
        s->owned_names.push_back(name);
        std::vector<std::int64_t> dims;
        OrtTypeInfo* ti = nullptr;
        st = api->SessionGetInputTypeInfo(s->session, i, &ti);
        if (s->Check(st, "SessionGetInputTypeInfo", error_out).empty() &&
            ti != nullptr) {
            const OrtTensorTypeAndShapeInfo* info = nullptr;
            if (api->CastTypeInfoToTensorInfo(ti, &info) == nullptr &&
                info != nullptr) {
#if defined(XER_ORT_FP16)
                ONNXTensorElementDataType type{};
                if (!s->Check(api->GetTensorElementType(info, &type), "GetTensorElementType", error_out).empty()) {
                    api->ReleaseTypeInfo(ti);
                    return nullptr;
                }
                if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) s->half_names.emplace_back(name);
#endif
                std::size_t nd = 0;
                if (api->GetDimensionsCount(info, &nd) == nullptr &&
                    nd > 0) {
                    dims.assign(nd, -1);
                    (void)s->Check(
                        api->GetDimensions(info, dims.data(), nd),
                        "GetDimensions", nullptr);
                }
            }
            api->ReleaseTypeInfo(ti);
        }
        s->input_dims.push_back(std::move(dims));
    }
    if (!s->Check(api->SessionGetOutputCount(s->session, &n_out),
                  "SessionGetOutputCount", error_out)
             .empty() ||
        n_out < 1) {
        if (error_out && error_out->empty())
            *error_out = "model has no outputs";
        return nullptr;
    }
    for (std::size_t i = 0; i < n_out; ++i) {
        char* oname = nullptr;
        st = api->SessionGetOutputName(s->session, i, s->alloc, &oname);
        if (!s->Check(st, "SessionGetOutputName", error_out).empty() ||
            oname == nullptr) {
            return nullptr;
        }
        s->output_names.emplace_back(oname);
        s->owned_names.push_back(oname);
    }
    for (const std::string& o : s->output_names) {
        s->output_name_ptrs.push_back(o.c_str());
    }
    return s;
}

std::unique_ptr<SessionImpl> SelectOrtSession(const std::string& path, const ProviderOptions& options,
                                              ProviderReport& report, std::string* error) {
    for (auto provider : {Provider::Cuda, Provider::DirectML, Provider::Cpu}) {
        if (provider == Provider::Cpu) {
            if (options.provider != Provider::Cpu && !options.allow_cpu_fallback) continue;
        } else if (options.provider != Provider::Auto && options.provider != provider) {
            continue;
        }
        const char* name = provider == Provider::Cuda ? "CUDA" :
                           provider == Provider::DirectML ? "DirectML" : "CPU";
        ProviderOptions attempt = options;
        attempt.provider = provider;
        std::string reason;
        if (auto session = MakeOrtSession(path, &attempt, &reason)) {
            report.selected = name;
            return session;
        }
        report.failures.emplace_back(std::string(name) + ": " +
                                     (reason.empty() ? "session creation failed" : reason));
    }
    for (const auto& message : report.failures) {
        if (!error->empty()) *error += " | ";
        *error += message;
    }
    return nullptr;
}
#endif  // XER_AI_ONNX_ONNXRUNTIME


}  // namespace

std::vector<BackendInfo> Backends() {
    std::vector<BackendInfo> rows;
    rows.reserve(2);
    {
        BackendInfo b;
        b.id = "onnxruntime";
#if defined(XER_AI_ONNX_ONNXRUNTIME)
        b.linked = true;
#if defined(_WIN32)
        // The configured DLL list is constant. C++ static initialization is
        // thread-safe, including concurrent first loads from multiple engines.
        static const std::string miss = ProbeDlls(XER_AI_ONNX_ORT_DLLS);
#else
        static const std::string miss;
#endif
        b.loadable = miss.empty();
        if (b.loadable) {
            b.detail = "ORT C API, execution provider selected at model load";
        } else {
            b.detail = "runtime probe failed" +
                       (miss.empty() ? std::string()
                                     : ": cannot load " + miss +
                                           " (missing or broken "
                                           "dependency closure)");
        }
#else
        b.detail = "not linked — onnxruntime not found at configure time";
#endif
        rows.push_back(std::move(b));
    }
    return rows;
}

std::string BackendReport() {
    std::ostringstream out;
    out << "ONNX session backends (YA.AIFindObject):\n";
    for (const BackendInfo& b : Backends()) {
        out << "  " << b.id;
        for (std::size_t n = std::strlen(b.id); n < 14; ++n) out << ' ';
        if (!b.linked) {
            out << ": not linked";
        } else {
            out << (b.loadable ? ": available" : ": linked, unloadable");
        }
        if (!b.detail.empty()) out << " — " << b.detail;
        out << '\n';
    }
    return out.str();
}

std::string ActiveBackendId() {
    for (const BackendInfo& b : Backends()) {
        if (b.linked && b.loadable) return b.id;
    }
    return {};
}

int ProbeInputSquare(const std::string& utf8_path) {
    // Only the header matters, but the graph is a single length-
    // delimited field so the whole file is read. Called once per
    // Session consumer load.
    std::ifstream in{ModelPath(utf8_path),
                     std::ios::binary};
    if (!in) return 0;
    std::vector<std::uint8_t> buf(
        (std::istreambuf_iterator<char>(in)),
        std::istreambuf_iterator<char>());
    const std::uint8_t* b = buf.data();
    const std::uint8_t* e = b + buf.size();
    const std::uint8_t* graph = nullptr;
    std::size_t graph_len = 0;
    PbForEachField(b, e, [&](int field, int wt, const std::uint8_t* d,
                             std::size_t len) {
        if (field == 7 && wt == 2) {   // ModelProto.graph
            graph = d;
            graph_len = len;
        }
    });
    if (graph == nullptr) return 0;
    std::vector<std::vector<std::int64_t>> input_dims;
    PbForEachField(graph, graph + graph_len,
                   [&](int field, int wt, const std::uint8_t* d,
                       std::size_t len) {
                       if (field == 11 && wt == 2) {   // graph.input
                           input_dims.push_back(
                               PbValueInfoDims(d, d + len));
                       }
                   });
    int fallback = 0;
    for (const auto& dims : input_dims) {
        if (dims.size() != 4 || dims[2] <= 0 || dims[2] != dims[3]) {
            continue;
        }
        if (dims[1] == 3) {   // prefer a 3-channel image input
            return static_cast<int>(dims[2]);
        }
        if (fallback == 0) fallback = static_cast<int>(dims[2]);
    }
    return fallback;
}

struct Session::Impl {
    std::unique_ptr<SessionImpl> session;
    std::string backend_id;
    ProviderReport providers;
    bool ready = false;
};

Session::Session() : impl_(std::make_unique<Impl>()) {}
Session::~Session() = default;
Session::Session(Session&&) noexcept = default;
Session& Session::operator=(Session&&) noexcept = default;

bool Session::Load(const std::string& utf8_model_path,
                   const std::string& backend,
                   std::string* error_out) {
    return LoadImpl(utf8_model_path, backend, nullptr, error_out);
}

bool Session::LoadWithOptions(const std::string& path, const ProviderOptions& options, std::string* error_out) {
    return LoadImpl(path, "", &options, error_out);
}

const ProviderReport& Session::Providers() const { return impl_->providers; }

bool Session::LoadImpl(const std::string& utf8_model_path, const std::string& backend,
                       const ProviderOptions* options, std::string* error_out) {
    if (error_out) error_out->clear();
    impl_->providers = {};
    impl_->session.reset();
    impl_->ready = false;
    impl_->backend_id.clear();

    if (options && options->device_id < 0) {
        if (error_out) *error_out = "device_id must be non-negative";
        return false;
    }
    std::error_code ec;
    if (utf8_model_path.empty() ||
        !std::filesystem::is_regular_file(
            ModelPath(utf8_model_path), ec)) {
        if (error_out) {
            *error_out = "model file not found: " +
                         (utf8_model_path.empty()
                              ? std::string("<empty path>")
                              : utf8_model_path);
        }
        return false;
    }

    const auto try_make = [&](const char* id, std::string* try_err)
        -> std::unique_ptr<SessionImpl> {
#if defined(XER_AI_ONNX_ONNXRUNTIME)
        if (std::strcmp(id, "onnxruntime") == 0) {
            if (options) return SelectOrtSession(utf8_model_path, *options, impl_->providers, try_err);
            return MakeOrtSession(utf8_model_path, nullptr, try_err);
        }
#endif
        (void)id;
        (void)try_err;
        return nullptr;
    };
    const auto can_use = [](const BackendInfo& b) {
        return b.linked && b.loadable;
    };

    std::string last_err;
    bool named_backend_seen = false;
    for (const BackendInfo& b : Backends()) {
        if (!backend.empty() && backend != b.id) continue;
        if (!can_use(b)) {
            if (backend == b.id) {
                named_backend_seen = true;
                last_err = std::string("backend '") + b.id +
                           "' not usable: " + b.detail;
            }
            continue;
        }
        named_backend_seen = true;
        std::string try_err;
        impl_->session = try_make(b.id, &try_err);
        if (impl_->session != nullptr) {
            impl_->backend_id = b.id;
            break;
        }
        last_err = try_err.empty() ? std::string("model rejected by ") +
                                         b.id
                                   : try_err;
    }
    if (impl_->session == nullptr) {
        if (error_out != nullptr) {
            if (!named_backend_seen) {
                *error_out = "no ONNX backend available "
                             "(onnxruntime missing)";
            } else {
                *error_out =
                    last_err.empty()
                        ? "model rejected by every backend"
                        : last_err;
            }
        }
        return false;
    }
    impl_->ready = true;
    return true;
}

bool Session::IsLoaded() const { return impl_->ready; }
const std::string& Session::BackendId() const {
    return impl_->backend_id;
}

const std::vector<std::string>& Session::InputNames() const {
    static const std::vector<std::string> kEmpty;
    return impl_->session ? impl_->session->input_names : kEmpty;
}

const std::vector<std::string>& Session::OutputNames() const {
    static const std::vector<std::string> kEmpty;
    return impl_->session ? impl_->session->output_names : kEmpty;
}

std::size_t Session::OutputCount() const {
    return impl_->session ? impl_->session->output_names.size() : 0;
}

std::vector<std::int64_t> Session::InputDims(std::size_t index) const {
    if (impl_->session && index < impl_->session->input_dims.size()) {
        return impl_->session->input_dims[index];
    }
    return {};
}

bool Session::Run(const std::vector<Input>& inputs,
                  std::vector<TensorView>* outs_out,
                  std::string* error_out) {
    if (!impl_->ready || impl_->session == nullptr ||
        outs_out == nullptr) {
        if (error_out) *error_out = "session not loaded";
        return false;
    }
    return impl_->session->Run(inputs, outs_out, error_out, 0, OutputCount());
}

bool Session::RunOutput(const std::vector<Input>& inputs, std::string_view name,
                        TensorView* output, std::string* error_out) {
    if (error_out) error_out->clear();
    if (!output || !IsLoaded()) {
        if (error_out) *error_out = output ? "session not loaded" : "missing output view";
        return false;
    }
    const auto& names = OutputNames();
    const auto it = std::find(names.begin(), names.end(), name);
    *output = {};
    if (it == names.end()) {
        if (error_out) *error_out = "unknown model output";
        return false;
    }
    std::vector<TensorView> values;
    if (!impl_->session->Run(inputs, &values, error_out, static_cast<size_t>(it - names.begin()), 1)) {
        if (error_out && error_out->empty()) *error_out = "expected a float32 output";
        return false;
    }
    *output = std::move(values.front());
    return true;
}

}  // namespace XER::AI::Onnx
