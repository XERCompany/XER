#include "gguf_reader.h"

#include <cstring>
#include <fstream>

namespace XER::AI::Llm {

namespace {

// ggml_type block sizes / type sizes — mirrors enum ggml_type in ggml.h.
// Only types valid in GGUF v3 files are listed; unknown entries are invalid.
struct TypeRow { const char* name; int bs; int ts; };
constexpr TypeRow kTypeTable[] = {
    {"F32", 1, 4},        // 0
    {"F16", 1, 2},        // 1
    {"Q4_0", 32, 18},     // 2
    {"Q4_1", 32, 20},     // 3
    {"", 0, 0},           // 4 (removed Q4_2)
    {"", 0, 0},           // 5 (removed Q4_3)
    {"Q5_0", 32, 22},     // 6
    {"Q5_1", 32, 24},     // 7
    {"Q8_0", 32, 34},     // 8
    {"Q8_1", 32, 36},     // 9
    {"Q2_K", 256, 84},    // 10
    {"Q3_K", 256, 110},   // 11
    {"Q4_K", 256, 144},   // 12
    {"Q5_K", 256, 176},   // 13
    {"Q6_K", 256, 210},   // 14
    {"Q8_K", 256, 292},   // 15
    {"IQ2_XXS", 256, 66}, // 16
    {"IQ2_XS", 256, 74},  // 17
    {"IQ3_XXS", 256, 98}, // 18
    {"IQ1_S", 256, 50},   // 19
    {"IQ4_NL", 32, 18},   // 20
    {"IQ3_S", 256, 110},  // 21
    {"IQ2_S", 256, 82},   // 22
    {"IQ4_XS", 256, 136}, // 23
    {"I8", 1, 1},         // 24
    {"I16", 1, 2},        // 25
    {"I32", 1, 4},        // 26
    {"I64", 1, 8},        // 27
    {"F64", 1, 8},        // 28
    {"IQ1_M", 256, 56},   // 29
    {"BF16", 1, 2},       // 30
};

struct Cursor {
    const uint8_t* data;
    size_t size;
    size_t pos = 0;
    bool fail = false;

    template <typename T>
    T Read() {
        T v{};
        if (pos + sizeof(T) > size) { fail = true; return v; }
        std::memcpy(&v, data + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    std::string ReadString() {
        const uint64_t len = Read<uint64_t>();
        if (fail || pos + len > size || len > (1u << 26)) { fail = true; return {}; }
        std::string s(reinterpret_cast<const char*>(data + pos), len);
        pos += len;
        return s;
    }
};

bool ReadValue(Cursor& cur, GgufValueType type, GgufValue* out) {
    out->type = type;
    switch (type) {
        case GgufValueType::kUint8:  out->u64 = cur.Read<uint8_t>(); break;
        case GgufValueType::kInt8:   out->i64 = cur.Read<int8_t>(); break;
        case GgufValueType::kUint16: out->u64 = cur.Read<uint16_t>(); break;
        case GgufValueType::kInt16:  out->i64 = cur.Read<int16_t>(); break;
        case GgufValueType::kUint32: out->u64 = cur.Read<uint32_t>(); break;
        case GgufValueType::kInt32:  out->i64 = cur.Read<int32_t>(); break;
        case GgufValueType::kFloat32: out->f64 = cur.Read<float>(); break;
        case GgufValueType::kBool:   out->boolean = cur.Read<uint8_t>() != 0; break;
        case GgufValueType::kString: out->str = cur.ReadString(); break;
        case GgufValueType::kUint64: out->u64 = cur.Read<uint64_t>(); break;
        case GgufValueType::kInt64:  out->i64 = cur.Read<int64_t>(); break;
        case GgufValueType::kFloat64: out->f64 = cur.Read<double>(); break;
        case GgufValueType::kArray: {
            const uint32_t elem_type = cur.Read<uint32_t>();
            const uint64_t count = cur.Read<uint64_t>();
            if (cur.fail || count > (1u << 24)) { cur.fail = true; return false; }
            out->array_type = static_cast<GgufValueType>(elem_type);
            out->array.resize(count);
            for (uint64_t i = 0; i < count; ++i) {
                if (!ReadValue(cur, out->array_type, &out->array[i])) return false;
            }
            break;
        }
    }
    return !cur.fail;
}

}  // namespace

GgmlTypeTraits GgmlTypeLookup(uint32_t type) {
    if (type >= sizeof(kTypeTable) / sizeof(kTypeTable[0])) return {};
    const TypeRow& row = kTypeTable[type];
    if (row.bs == 0) return {};
    return {row.bs, row.ts, true};
}

const char* GgmlTypeName(uint32_t type) {
    if (type >= sizeof(kTypeTable) / sizeof(kTypeTable[0])) return "?";
    return kTypeTable[type].name[0] ? kTypeTable[type].name : "?";
}

bool GgufFile::Load(const std::string& path, std::string* error_out) {
    auto fail = [&](const std::string& msg) {
        if (error_out) *error_out = msg;
        return false;
    };
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return fail("cannot open: " + path);
    const std::streamsize file_size = file.tellg();
    if (file_size < 24) return fail("file too small");
    file.seekg(0);
    file_image_.resize(static_cast<size_t>(file_size));
    file.read(reinterpret_cast<char*>(file_image_.data()), file_size);
    if (!file) return fail("read error");

    Cursor cur{file_image_.data(), file_image_.size(), 0, false};
    if (cur.Read<uint32_t>() != 0x46554747) {  // "GGUF" little-endian
        return fail("bad magic");
    }
    version_ = cur.Read<uint32_t>();
    if (version_ < 2 || version_ > 3) return fail("unsupported version");
    const uint64_t tensor_count = cur.Read<uint64_t>();
    const uint64_t kv_count = cur.Read<uint64_t>();
    if (cur.fail || tensor_count > (1u << 20) || kv_count > (1u << 20)) {
        return fail("implausible counts");
    }

    metadata_.reserve(kv_count);
    for (uint64_t i = 0; i < kv_count; ++i) {
        const std::string key = cur.ReadString();
        const uint32_t vtype = cur.Read<uint32_t>();
        if (cur.fail) return fail("truncated metadata");
        GgufValue value;
        if (!ReadValue(cur, static_cast<GgufValueType>(vtype), &value)) {
            return fail("bad metadata value for key: " + key);
        }
        metadata_.emplace_back(key, std::move(value));
    }

    if (const GgufValue* align = Find("general.alignment")) {
        alignment_ = static_cast<uint32_t>(align->u64 ? align->u64 : 32);
    }

    tensors_.reserve(tensor_count);
    for (uint64_t i = 0; i < tensor_count; ++i) {
        GgufTensorInfo info;
        info.name = cur.ReadString();
        const uint32_t ndims = cur.Read<uint32_t>();
        if (cur.fail || ndims > 8) return fail("bad tensor info");
        for (uint32_t d = 0; d < ndims; ++d) {
            info.dims.push_back(static_cast<int64_t>(cur.Read<uint64_t>()));
        }
        info.ggml_type = cur.Read<uint32_t>();
        info.offset = cur.Read<uint64_t>();
        if (cur.fail) return fail("truncated tensor infos");
        tensors_.push_back(std::move(info));
    }

    // Tensor data blob starts at the next alignment boundary.
    tensor_data_offset_ = (cur.pos + alignment_ - 1) / alignment_ * alignment_;
    if (tensor_data_offset_ > file_image_.size()) return fail("data offset beyond EOF");

    // Validate tensor extents against the file size.
    for (const GgufTensorInfo& info : tensors_) {
        const GgmlTypeTraits traits = GgmlTypeLookup(info.ggml_type);
        if (!traits.valid) continue;  // unknown type — tolerate, skip check
        int64_t elements = 1;
        for (int64_t d : info.dims) elements *= d;
        const size_t bytes = static_cast<size_t>((elements + traits.block_size - 1) / traits.block_size) * traits.type_size;
        if (tensor_data_offset_ + info.offset + bytes > file_image_.size()) {
            return fail("tensor data beyond EOF: " + info.name);
        }
    }
    loaded_ = true;
    return true;
}

const GgufValue* GgufFile::Find(const std::string& key) const {
    for (const auto& kv : metadata_) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

std::string GgufFile::GetString(const std::string& key, const std::string& fallback) const {
    const GgufValue* v = Find(key);
    if (!v || v->type != GgufValueType::kString) return fallback;
    return v->str;
}

int64_t GgufFile::GetInt(const std::string& key, int64_t fallback) const {
    const GgufValue* v = Find(key);
    if (!v) return fallback;
    if (v->type == GgufValueType::kBool) return v->boolean ? 1 : 0;
    return v->u64 ? static_cast<int64_t>(v->u64) : v->i64;
}

const GgufTensorInfo* GgufFile::FindTensor(const std::string& name) const {
    for (const GgufTensorInfo& t : tensors_) {
        if (t.name == name) return &t;
    }
    return nullptr;
}

bool GgufFile::TensorData(const GgufTensorInfo& info, const uint8_t** data, size_t* size) const {
    if (!loaded_) return false;
    const GgmlTypeTraits traits = GgmlTypeLookup(info.ggml_type);
    if (!traits.valid) return false;
    int64_t elements = 1;
    for (int64_t d : info.dims) elements *= d;
    const size_t bytes = static_cast<size_t>((elements + traits.block_size - 1) / traits.block_size) * traits.type_size;
    if (tensor_data_offset_ + info.offset + bytes > file_image_.size()) return false;
    *data = file_image_.data() + tensor_data_offset_ + info.offset;
    *size = bytes;
    return true;
}

}  // namespace XER::AI::Llm
