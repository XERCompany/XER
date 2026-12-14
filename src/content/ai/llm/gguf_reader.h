#pragma once

// GGUF model file reader (spec: ggml-org/ggml docs/gguf.md, format v3).
// Parses the header, metadata key-value pairs and the tensor catalog;
// tensor data is memory-mapped lazily through offsets, never copied.

#include <cstdint>
#include <string>
#include <vector>

namespace XER::AI::Llm {

enum class GgufValueType : uint32_t {
    kUint8 = 0, kInt8 = 1, kUint16 = 2, kInt16 = 3,
    kUint32 = 4, kInt32 = 5, kFloat32 = 6, kBool = 7,
    kString = 8, kArray = 9, kUint64 = 10, kInt64 = 11, kFloat64 = 12,
};

struct GgufValue {
    GgufValueType type = GgufValueType::kUint8;
    // Scalar slots — use by type. Arrays fill `array` with elementwise
    // scalar values (strings included) and set array_type.
    uint64_t u64 = 0;
    int64_t i64 = 0;
    double f64 = 0;
    bool boolean = false;
    std::string str;
    GgufValueType array_type = GgufValueType::kUint8;
    std::vector<GgufValue> array;
};

struct GgufTensorInfo {
    std::string name;
    std::vector<int64_t> dims;  // dims[0] is the fastest-varying (ggml order)
    uint32_t ggml_type = 0;     // enum ggml_type value
    uint64_t offset = 0;        // relative to the tensor data blob start
};

class GgufFile {
public:
    // Parse header + metadata + tensor infos. Returns false on malformed input.
    bool Load(const std::string& path, std::string* error_out = nullptr);

    bool IsLoaded() const { return loaded_; }
    uint32_t Version() const { return version_; }
    uint32_t Alignment() const { return alignment_; }
    uint64_t TensorDataOffset() const { return tensor_data_offset_; }  // absolute file offset

    // Metadata lookup — nullptr when absent.
    const GgufValue* Find(const std::string& key) const;
    std::string GetString(const std::string& key, const std::string& fallback = "") const;
    int64_t GetInt(const std::string& key, int64_t fallback = -1) const;

    const std::vector<GgufTensorInfo>& Tensors() const { return tensors_; }
    const GgufTensorInfo* FindTensor(const std::string& name) const;

    // Raw tensor bytes — zero-copy view into the file image.
    bool TensorData(const GgufTensorInfo& info, const uint8_t** data, size_t* size) const;

private:
    bool loaded_ = false;
    uint32_t version_ = 0;
    uint32_t alignment_ = 32;
    uint64_t tensor_data_offset_ = 0;
    std::vector<uint8_t> file_image_;
    std::vector<std::pair<std::string, GgufValue>> metadata_;
    std::vector<GgufTensorInfo> tensors_;
};

// ggml quantized type helpers — block size / type size needed to compute
// tensor byte sizes without linking ggml.
struct GgmlTypeTraits {
    int block_size = 0;   // elements per block
    int type_size = 0;    // bytes per block
    bool valid = false;
};
GgmlTypeTraits GgmlTypeLookup(uint32_t type);
const char* GgmlTypeName(uint32_t type);

}  // namespace XER::AI::Llm
