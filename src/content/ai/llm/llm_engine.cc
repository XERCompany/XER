#include "llm_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <random>

#if defined(__x86_64__) || defined(_M_X64)
#define XER_LLM_X64 1
#include <immintrin.h>
#endif

namespace XER::AI::Llm {


namespace {

// IEEE 754 half -> single conversion.
inline float F16ToF32(uint16_t h) {
    const uint32_t sign = (h & 0x8000) << 16;
    const uint32_t exp = (h >> 10) & 0x1F;
    const uint32_t mant = h & 0x3FF;
    uint32_t bits;
    if (exp == 0) {
        // Subnormal half: scale into normal float range.
        if (mant == 0) {
            bits = sign;
        } else {
            // Normalize: shift mantissa so bit 10 is the implicit leading one.
            // mant = 1.f * 2^p  =>  value = 1.f * 2^(p-24)  =>  fexp = 127 + p - 24.
            int e = 0;
            uint32_t m = mant;
            while (!(m & 0x400)) { m <<= 1; --e; }
            m &= 0x3FF;
            const uint32_t fexp = 127 - 15 + e + 1;
            bits = sign | (fexp << 23) | (m << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000 | (mant << 13);
    } else {
        bits = sign | ((exp + 112) << 23) | (mant << 13);
    }
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

inline uint16_t ReadU16(const uint8_t* p) {
    uint16_t v;
    std::memcpy(&v, p, 2);
    return v;
}

// --- Quantized dot products ----------------------------------------------
// Each computes sum(x[i] * w[i]) where w is a quantized row of n elements.

// Q4_0: blocks of 32 — fp16 scale d, then 16 bytes of 4-bit two-sided quants.
float DotQ4_0(const uint8_t* w, const float* x, int n) {
    float sum = 0.0f;
    const int nb = n / 32;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const uint8_t* qs = w + 2;
        float block = 0.0f;
        for (int i = 0; i < 16; ++i) {
            const int lo = (qs[i] & 0x0F) - 8;
            const int hi = (qs[i] >> 4) - 8;
            block += x[b * 32 + i] * lo + x[b * 32 + 16 + i] * hi;
        }
        sum += block * d;
        w += 18;
    }
    return sum;
}

#ifdef XER_LLM_X64
inline bool HasAvx2();
__attribute__((target("avx2,fma"))) inline float DotQ8_0Avx(const uint8_t* w, const float* x, int n);
#endif

// Q8_0: blocks of 32 — fp16 scale d, then 32 int8 quants.
float DotQ8_0(const uint8_t* w, const float* x, int n) {
#ifdef XER_LLM_X64
    if (HasAvx2()) return DotQ8_0Avx(w, x, n);
#endif
    float sum = 0.0f;
    const int nb = n / 32;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const int8_t* qs = reinterpret_cast<const int8_t*>(w + 2);
        float block = 0.0f;
        for (int i = 0; i < 32; ++i) block += x[b * 32 + i] * qs[i];
        sum += block * d;
        w += 34;
    }
    return sum;
}

float DotF16(const uint8_t* w, const float* x, int n) {
    float sum = 0.0f;
    for (int i = 0; i < n; ++i) sum += x[i] * F16ToF32(ReadU16(w + i * 2));
    return sum;
}

float DotF32(const uint8_t* w, const float* x, int n) {
    float sum = 0.0f;
    for (int i = 0; i < n; ++i) {
        float v;
        std::memcpy(&v, w + i * 4, 4);
        sum += x[i] * v;
    }
    return sum;
}

// --- K-quant row dequantization (256-element super-blocks) ---------------
// Layouts verified against the reference implementations in the gguf
// python package (ggml-org) — scalar translation of the vectorized paths.

// Q4_K block: fp16 d, fp16 dmin, 12 packed scale bytes, 128 quant bytes.
inline void DequantRowQ4K(const uint8_t* w, float* out, int n) {
    const int nb = n / 256;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const float dm = F16ToF32(ReadU16(w + 2));
        const uint8_t* scales = w + 4;
        const uint8_t* qs = w + 16;
        // Scale unpack — 6-bit values, high bits in bytes 8..11.
        uint8_t sc[8], mn[8];
        for (int j = 0; j < 4; ++j) {
            sc[j] = scales[j] & 0x3F;
            mn[j] = scales[j + 4] & 0x3F;
        }
        for (int j = 4; j < 8; ++j) {
            sc[j] = (scales[j + 4] & 0x0F) | ((scales[j - 4] >> 2) & 0x30);
            mn[j] = (scales[j + 4] >> 4) | ((scales[j] >> 2) & 0x30);
        }
        for (int j = 0; j < 8; ++j) {
            const float sd = d * sc[j];
            const float sm = dm * mn[j];
            const int shift = (j & 1) * 4;
            const uint8_t* qrow = qs + (j >> 1) * 32;
            float* out_row = out + b * 256 + j * 32;
            for (int l = 0; l < 32; ++l) {
                out_row[l] = sd * ((qrow[l] >> shift) & 0x0F) - sm;
            }
        }
        w += 144;
    }
}

// Q6_K block: 128 ql bytes, 64 qh bytes, 16 int8 scales, fp16 d.
inline void DequantRowQ6K(const uint8_t* w, float* out, int n) {
    const int nb = n / 256;
    for (int b = 0; b < nb; ++b) {
        const uint8_t* ql = w;
        const uint8_t* qh = w + 128;
        const int8_t* sc = reinterpret_cast<const int8_t*>(w + 192);
        const float d = F16ToF32(ReadU16(w + 208));
        float* y = out + b * 256;
        for (int half = 0; half < 2; ++half) {
            for (int l = 0; l < 32; ++l) {
                const int is = l / 16;
                const int8_t q1 = static_cast<int8_t>((ql[l] & 0xF) | (((qh[l] >> 0) & 3) << 4)) - 32;
                const int8_t q2 = static_cast<int8_t>((ql[l + 32] & 0xF) | (((qh[l] >> 2) & 3) << 4)) - 32;
                const int8_t q3 = static_cast<int8_t>((ql[l] >> 4) | (((qh[l] >> 4) & 3) << 4)) - 32;
                const int8_t q4 = static_cast<int8_t>((ql[l + 32] >> 4) | (((qh[l] >> 6) & 3) << 4)) - 32;
                y[l] = d * sc[is + 0] * q1;
                y[l + 32] = d * sc[is + 2] * q2;
                y[l + 64] = d * sc[is + 4] * q3;
                y[l + 96] = d * sc[is + 6] * q4;
            }
            ql += 64;
            qh += 32;
            sc += 8;
            y += 128;
        }
        w += 210;
    }
}

// Q5_K block: fp16 d, fp16 dmin, 12 scale bytes, 32 qh bytes, 128 qs bytes.
inline void DequantRowQ5K(const uint8_t* w, float* out, int n) {
    const int nb = n / 256;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const float dm = F16ToF32(ReadU16(w + 2));
        const uint8_t* scales = w + 4;
        const uint8_t* qh = w + 16;
        const uint8_t* qs = w + 48;
        uint8_t sc[8], mn[8];
        for (int j = 0; j < 4; ++j) {
            sc[j] = scales[j] & 0x3F;
            mn[j] = scales[j + 4] & 0x3F;
        }
        for (int j = 4; j < 8; ++j) {
            sc[j] = (scales[j + 4] & 0x0F) | ((scales[j - 4] >> 2) & 0x30);
            mn[j] = (scales[j + 4] >> 4) | ((scales[j] >> 2) & 0x30);
        }
        for (int j = 0; j < 8; ++j) {
            const float sd = d * sc[j];
            const float sm = dm * mn[j];
            const int shift = (j & 1) * 4;
            const uint8_t* qrow = qs + (j >> 1) * 32;
            float* out_row = out + b * 256 + j * 32;
            for (int l = 0; l < 32; ++l) {
                // High bit for element (j,l) is bit j of qh byte l.
                const uint8_t hbit = (qh[l] >> j) & 1;
                const uint8_t q = ((qrow[l] >> shift) & 0x0F) | (hbit << 4);
                out_row[l] = sd * q - sm;
            }
        }
        w += 176;
    }
}

// Q5_0 block: fp16 scale, 4 high-bit bytes, 16 nibble bytes — 32 values.
inline void DequantRowQ5_0(const uint8_t* w, float* out, int n) {
    const int nb = n / 32;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        uint32_t qh;
        std::memcpy(&qh, w + 2, 4);
        const uint8_t* qs = w + 6;
        for (int i = 0; i < 16; ++i) {
            const int lo = (qs[i] & 0x0F) | (((qh >> i) & 1) << 4);
            const int hi = (qs[i] >> 4) | (((qh >> (i + 16)) & 1) << 4);
            out[b * 32 + i] = (lo - 16) * d;
            out[b * 32 + 16 + i] = (hi - 16) * d;
        }
        w += 22;
    }
}

// Q4_0 row dequant mirror of the fused kernel layout.
inline void DequantRowQ4_0(const uint8_t* w, float* out, int n) {
    const int nb = n / 32;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const uint8_t* qs = w + 2;
        for (int i = 0; i < 16; ++i) {
            out[b * 32 + i] = ((qs[i] & 0x0F) - 8) * d;
            out[b * 32 + 16 + i] = ((qs[i] >> 4) - 8) * d;
        }
        w += 18;
    }
}

// Q8_0 row dequant.
inline void DequantRowQ8_0(const uint8_t* w, float* out, int n) {
    const int nb = n / 32;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const int8_t* qs = reinterpret_cast<const int8_t*>(w + 2);
        for (int i = 0; i < 32; ++i) out[b * 32 + i] = qs[i] * d;
        w += 34;
    }
}

inline float DotF32Dispatch(const float* a, const float* b, int n);

// Fused Q5_0 dot: dequant a 32-value block into a tiny local buffer and
// accumulate immediately — avoids the full-row scratch roundtrip that
// dominates memory traffic in the dequant-then-dot path.
inline float DotQ5_0Fused(const uint8_t* w, const float* x, int n) {
    float total = 0.0f;
    const int nb = n / 32;
    alignas(32) float buf[32];
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        uint32_t qh;
        std::memcpy(&qh, w + 2, 4);
        const uint8_t* qs = w + 6;
        for (int i = 0; i < 16; ++i) {
            const int lo = (qs[i] & 0x0F) | (((qh >> i) & 1) << 4);
            const int hi = (qs[i] >> 4) | (((qh >> (i + 16)) & 1) << 4);
            buf[i] = (lo - 16) * d;
            buf[16 + i] = (hi - 16) * d;
        }
        total += DotF32Dispatch(buf, x + b * 32, 32);
        w += 22;
    }
    return total;
}

// Row dequant dispatch. Covers the quant types real models mix; returns
// false when the type has no dequant path here.
bool DequantRowByType(uint32_t type, const uint8_t* w, float* out, int n) {
    switch (type) {
        case 2: DequantRowQ4_0(w, out, n); return true;  // Q4_0
        case 6: DequantRowQ5_0(w, out, n); return true;  // Q5_0
        case 8: DequantRowQ8_0(w, out, n); return true;  // Q8_0
        case 12: DequantRowQ4K(w, out, n); return true;  // Q4_K
        case 13: DequantRowQ5K(w, out, n); return true;  // Q5_K
        case 14: DequantRowQ6K(w, out, n); return true;  // Q6_K
        default: return false;
    }
}

// Dispatch by ggml type. Returns false for unsupported quant types.
bool DotByType(uint32_t type, const uint8_t* w, const float* x, int n, float* out) {
    switch (type) {
        case 0: *out = DotF32(w, x, n); return true;   // F32
        case 1: *out = DotF16(w, x, n); return true;   // F16
        case 2: *out = DotQ4_0(w, x, n); return true;  // Q4_0
        case 8: *out = DotQ8_0(w, x, n); return true;  // Q8_0
        default: return false;
    }
}

// --- SIMD dot products (AVX2/FMA with runtime dispatch) -------------------
#ifdef XER_LLM_X64
inline bool HasAvx2() {
    static const bool yes = [] {
        unsigned eax, ebx, ecx, edx;
        // cpuid leaf 7 ebx bit 5 = AVX2; leaf 1 ecx bit 28 = AVX, bit 12 = FMA
        eax = 1; ecx = 0;
        __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
        const bool avx = (ecx & (1u << 28)) != 0;
        const bool fma = (ecx & (1u << 12)) != 0;
        eax = 7; ecx = 0;
        __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
        const bool avx2 = (ebx & (1u << 5)) != 0;
        return avx && fma && avx2;
    }();
    return yes;
}

// 8-wide FMA dot over f32 rows.
__attribute__((target("avx2,fma"))) inline float DotF32Avx(const float* a, const float* b, int n) {
    __m256 acc0 = _mm256_setzero_ps();
    __m256 acc1 = _mm256_setzero_ps();
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), acc0);
        acc1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), acc1);
    }
    for (; i + 8 <= n; i += 8)
        acc0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), acc0);
    acc0 = _mm256_add_ps(acc0, acc1);
    // horizontal sum
    __m128 lo = _mm256_castps256_ps128(acc0);
    __m128 hi = _mm256_extractf128_ps(acc0, 1);
    lo = _mm_add_ps(lo, hi);
    lo = _mm_add_ps(lo, _mm_movehl_ps(lo, lo));
    lo = _mm_add_ss(lo, _mm_shuffle_ps(lo, lo, 1));
    float sum = _mm_cvtss_f32(lo);
    for (; i < n; ++i) sum += a[i] * b[i];
    return sum;
}
#endif  // XER_LLM_X64

#ifdef XER_LLM_X64
// Q8_0 fused dot: 32 int8 quants + fp16 scale per block. Widens int8 to f32
// in SIMD (8 lanes at a time) and accumulates with FMA.
__attribute__((target("avx2,fma"))) inline float DotQ8_0Avx(const uint8_t* w, const float* x, int n) {
    float total = 0.0f;
    const int nb = n / 32;
    for (int b = 0; b < nb; ++b) {
        const float d = F16ToF32(ReadU16(w));
        const int8_t* qs = reinterpret_cast<const int8_t*>(w + 2);
        const float* xb = x + b * 32;
        __m256 acc = _mm256_setzero_ps();
        for (int half = 0; half < 4; ++half) {
            // load 8 int8, widen to 8 int32, convert to f32
            __m128i q8 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(qs + half * 8));
            __m256i q32 = _mm256_cvtepi8_epi32(q8);
            __m256 qf = _mm256_cvtepi32_ps(q32);
            acc = _mm256_fmadd_ps(qf, _mm256_loadu_ps(xb + half * 8), acc);
        }
        __m128 lo = _mm256_castps256_ps128(acc);
        __m128 hi = _mm256_extractf128_ps(acc, 1);
        lo = _mm_add_ps(lo, hi);
        lo = _mm_add_ps(lo, _mm_movehl_ps(lo, lo));
        lo = _mm_add_ss(lo, _mm_shuffle_ps(lo, lo, 1));
        total += d * _mm_cvtss_f32(lo);
        w += 34;
    }
    return total;
}
#endif

// Dispatching f32 dot — AVX2 when the cpu supports it, scalar otherwise.
inline float DotF32Dispatch(const float* a, const float* b, int n) {
#ifdef XER_LLM_X64
    if (HasAvx2()) return DotF32Avx(a, b, n);
#endif
    float acc = 0.0f;
    for (int i = 0; i < n; ++i) acc += a[i] * b[i];
    return acc;
}

inline void RmsNorm(float* out, const float* x, const float* weight, int n, float eps) {
    double ss = 0;
    for (int i = 0; i < n; ++i) ss += static_cast<double>(x[i]) * x[i];
    const float scale = 1.0f / std::sqrt(static_cast<float>(ss / n) + eps);
    for (int i = 0; i < n; ++i) out[i] = x[i] * scale * weight[i];
}

inline void Softmax(float* x, int n) {
    const float mx = *std::max_element(x, x + n);
    double sum = 0;
    for (int i = 0; i < n; ++i) { x[i] = std::exp(x[i] - mx); sum += x[i]; }
    const float inv = static_cast<float>(1.0 / sum);
    for (int i = 0; i < n; ++i) x[i] *= inv;
}

}  // namespace

struct LlmEngine::Impl {
    // Dequantized small tensors (norms, embeddings stay in gguf image).
    std::vector<float> output_norm;
    std::vector<std::vector<float>> attn_norm, ffn_norm;
    // Optional attention biases (qwen2-family archs carry them).
    std::vector<std::vector<float>> attn_q_bias, attn_k_bias, attn_v_bias;
    // KV cache: [layer][kv_head][pos][head_dim].
    int head_dim = 0;
    std::vector<std::vector<float>> key_cache, value_cache;  // flat per layer
    int cache_len = 0;
};

LlmEngine::LlmEngine() = default;
LlmEngine::~LlmEngine() = default;

bool LlmEngine::Load(const std::string& path, std::string* error_out) {
    if (!gguf_.Load(path, error_out)) return false;
    const std::string arch = gguf_.GetString("general.architecture");
    if (arch.empty()) {
        if (error_out) *error_out = "general.architecture missing";
        return false;
    }
    info_.architecture = arch;
    const std::string p = arch + ".";  // metadata prefix
    n_embd_ = static_cast<int>(gguf_.GetInt(p + "embedding_length", 0));
    n_layer_ = static_cast<int>(gguf_.GetInt(p + "block_count", 0));
    n_head_ = static_cast<int>(gguf_.GetInt(p + "attention.head_count", 0));
    n_head_kv_ = static_cast<int>(gguf_.GetInt(p + "attention.head_count_kv", n_head_));
    n_ctx_ = static_cast<int>(gguf_.GetInt(p + "context_length", 512));
    n_ff_ = static_cast<int>(gguf_.GetInt(p + "feed_forward_length", 0));
    rope_freq_base_ = static_cast<float>(gguf_.GetInt(p + "rope.freq_base", 10000));
    if (const GgufValue* v = gguf_.Find(p + "rope.freq_base")) {
        rope_freq_base_ = static_cast<float>(v->f64 ? v->f64 : v->u64);
    }
    if (const GgufValue* v = gguf_.Find(p + "attention.layer_norm_rms_epsilon")) {
        rms_norm_eps_ = static_cast<float>(v->f64);
    }
    if (n_embd_ <= 0 || n_layer_ <= 0 || n_head_ <= 0) {
        if (error_out) *error_out = "missing architecture metadata";
        return false;
    }
    if (!tokenizer_.Load(gguf_, error_out)) return false;
    n_vocab_ = tokenizer_.VocabSize();
    info_.context_length = n_ctx_;
    info_.embedding_dim = n_embd_;
    info_.layer_count = n_layer_;
    info_.head_count = n_head_;
    info_.head_count_kv = n_head_kv_;
    info_.vocab_size = n_vocab_;

    impl_ = std::make_unique<Impl>();
    impl_->head_dim = n_embd_ / n_head_;

    // Dequantize the tiny norm vectors once — they are F32 in practice but
    // tolerate F16.
    auto load_vec = [&](const std::string& name, std::vector<float>* out) -> bool {
        const GgufTensorInfo* t = gguf_.FindTensor(name);
        if (!t) return false;
        const uint8_t* data;
        size_t size;
        if (!gguf_.TensorData(*t, &data, &size)) return false;
        out->assign(n_embd_, 1.0f);
        // Norm weights are vectors, not matmul rows — read elementwise.
        for (int i = 0; i < n_embd_; ++i) {
            if (t->ggml_type == 0) {
                std::memcpy(&(*out)[i], data + i * 4, 4);
            } else if (t->ggml_type == 1) {
                (*out)[i] = F16ToF32(ReadU16(data + i * 2));
            } else {
                return false;
            }
        }
        return true;
    };
    if (!load_vec("output_norm.weight", &impl_->output_norm)) {
        if (error_out) *error_out = "output_norm.weight missing/unsupported";
        return false;
    }
    impl_->attn_norm.resize(n_layer_);
    impl_->ffn_norm.resize(n_layer_);
    impl_->key_cache.resize(n_layer_);
    impl_->value_cache.resize(n_layer_);
    for (int l = 0; l < n_layer_; ++l) {
        if (!load_vec("blk." + std::to_string(l) + ".attn_norm.weight", &impl_->attn_norm[l])) {
            if (error_out) *error_out = "attn_norm missing at layer " + std::to_string(l);
            return false;
        }
        if (!load_vec("blk." + std::to_string(l) + ".ffn_norm.weight", &impl_->ffn_norm[l])) {
            if (error_out) *error_out = "ffn_norm missing at layer " + std::to_string(l);
            return false;
        }
    }
    // Optional attention bias vectors (qwen2-family). Load elementwise when
    // present; absence is fine — llama-family models have no biases.
    impl_->attn_q_bias.resize(n_layer_);
    impl_->attn_k_bias.resize(n_layer_);
    impl_->attn_v_bias.resize(n_layer_);
    auto load_bias = [&](const std::string& name, std::vector<float>* out) {
        const GgufTensorInfo* bt = gguf_.FindTensor(name);
        if (!bt) return false;
        const uint8_t* data;
        size_t size;
        if (!gguf_.TensorData(*bt, &data, &size)) return false;
        const int64_t count = bt->dims.empty() ? 0 : bt->dims[0];
        out->assign(count, 0.0f);
        for (int64_t i = 0; i < count; ++i) {
            if (bt->ggml_type == 0) {
                std::memcpy(&(*out)[i], data + i * 4, 4);
            } else if (bt->ggml_type == 1) {
                (*out)[i] = F16ToF32(ReadU16(data + i * 2));
            } else {
                out->clear();
                return false;
            }
        }
        return true;
    };
    for (int l = 0; l < n_layer_; ++l) {
        const std::string lp = "blk." + std::to_string(l) + ".";
        load_bias(lp + "attn_q.bias", &impl_->attn_q_bias[l]);
        load_bias(lp + "attn_k.bias", &impl_->attn_k_bias[l]);
        load_bias(lp + "attn_v.bias", &impl_->attn_v_bias[l]);
    }
    loaded_ = true;
    return true;
}

namespace {

// --- Minimal persistent thread pool for row-parallel matmuls -------------
// Workers are spawned lazily on first use and reused across all matmuls of
// the generation loop. Row ranges are contiguous chunks — no false sharing
// beyond chunk boundaries.
class RowPool {
public:
    static RowPool& Get() {
        static RowPool pool;
        return pool;
    }

    int Workers() const { return n_; }

    // Invoke fn(row) for rows [0, rows) across the pool; blocks until done.
    void Run(int64_t rows, const std::function<void(int64_t)>& fn) {
        std::unique_lock<std::mutex> lk(mtx_);
        fn_ = &fn;
        rows_ = rows;
        ++generation_;
        remaining_ = n_;
        cv_work_.notify_all();
        cv_done_.wait(lk, [&] { return remaining_ == 0; });
        fn_ = nullptr;
    }

private:
    RowPool() {
        n_ = std::max(2, std::min<int>(16, static_cast<int>(std::thread::hardware_concurrency())));
        threads_.reserve(n_);
        for (int idx = 0; idx < n_; ++idx) {
            threads_.emplace_back([this, idx] {
                uint64_t seen = 0;
                for (;;) {
                    const std::function<void(int64_t)>* fn = nullptr;
                    int64_t rows = 0;
                    {
                        std::unique_lock<std::mutex> lk(mtx_);
                        cv_work_.wait(lk, [&] { return generation_ != seen; });
                        seen = generation_;
                        fn = fn_;
                        rows = rows_;
                    }
                    if (fn) {
                        // Contiguous chunk for this worker.
                        const int64_t chunk = (rows + n_ - 1) / n_;
                        const int64_t lo = static_cast<int64_t>(idx) * chunk;
                        const int64_t hi = std::min(rows, lo + chunk);
                        for (int64_t j = lo; j < hi; ++j) (*fn)(j);
                    }
                    {
                        std::lock_guard<std::mutex> lk(mtx_);
                        if (--remaining_ == 0) cv_done_.notify_one();
                    }
                }
            });
            threads_.back().detach();
        }
    }

    int n_ = 0;
    std::vector<std::thread> threads_;
    std::mutex mtx_;
    std::condition_variable cv_work_, cv_done_;
    const std::function<void(int64_t)>* fn_ = nullptr;
    int64_t rows_ = 0;
    uint64_t generation_ = 0;
    int remaining_ = 0;
};

// Row-indexed matmul over quantized weights: out[j] = dot(W_row_j, x).
// ggml weight layout: dims[0] = input features, rows = output features.
bool MatmulRows(std::vector<float>* out, const GgufFile& gguf, const GgufTensorInfo& t,
                const float* x, int in_features) {
    const uint8_t* data;
    size_t size;
    if (!gguf.TensorData(t, &data, &size)) return false;
    const int64_t rows = t.dims.size() >= 2 ? t.dims[1] : 1;
    const GgmlTypeTraits traits = GgmlTypeLookup(t.ggml_type);
    if (!traits.valid || in_features % traits.block_size != 0) return false;
    const size_t row_bytes = static_cast<size_t>(in_features / traits.block_size) * traits.type_size;
    out->resize(rows);
    const bool fused = t.ggml_type == 0 || t.ggml_type == 1 || t.ggml_type == 2 || t.ggml_type == 8;
    // Q5_0/K-quants take the dequantize-then-dot path below.
    // Parallel rows — dequant/dot paths are pure per row, so chunks are
    // independent. Small matrices stay serial below the parallel cutoff.
    const bool parallel = rows * static_cast<int64_t>(in_features) >= 128 * 1024;
    if (fused) {
        bool ok = true;
        auto work = [&](int64_t j) {
            if (!DotByType(t.ggml_type, data + j * row_bytes, x, in_features, &(*out)[j])) ok = false;
        };
        if (parallel) {
            RowPool::Get().Run(rows, work);
        } else {
            for (int64_t j = 0; j < rows; ++j) work(j);
        }
        return ok;
    }
    // Q5_0/K-quants: dequantize the row into per-thread scratch, f32 dot.
    bool ok = true;
    auto work = [&](int64_t j) {
        if (t.ggml_type == 6) {  // Q5_0 — fused dequant+dot, no scratch traffic
            (*out)[j] = DotQ5_0Fused(data + j * row_bytes, x, in_features);
            return;
        }
        thread_local std::vector<float> scratch;
        scratch.resize(in_features);
        if (!DequantRowByType(t.ggml_type, data + j * row_bytes, scratch.data(), in_features)) {
            ok = false;
            return;
        }
        (*out)[j] = DotF32Dispatch(scratch.data(), x, in_features);
    };
    if (parallel) {
        RowPool::Get().Run(rows, work);
    } else {
        for (int64_t j = 0; j < rows; ++j) work(j);
    }
    return ok;
}

}  // namespace

std::string LlmEngine::Generate(const std::string& prompt, const LlmGenerateOptions& options) {
    if (!loaded_) return {};
    return GenerateTokens(tokenizer_.Encode(prompt, true), options);
}

std::string LlmEngine::GenerateTokens(const std::vector<int32_t>& tokens, const LlmGenerateOptions& options) {
    if (!loaded_) return {};
    std::string output;

    uint64_t seed = options.seed ? options.seed : std::random_device{}();
    std::mt19937_64 rng(seed);

    impl_->cache_len = 0;
    const int head_dim = impl_->head_dim;
    const int kv_dim = n_head_kv_ * head_dim;
    for (int l = 0; l < n_layer_; ++l) {
        impl_->key_cache[l].assign(static_cast<size_t>(n_ctx_) * kv_dim, 0.0f);
        impl_->value_cache[l].assign(static_cast<size_t>(n_ctx_) * kv_dim, 0.0f);
    }

    std::vector<float> logits(n_vocab_);
    int32_t next_token = -1;
    int generated = 0;

    const GgufTensorInfo* embd_t = gguf_.FindTensor("token_embd.weight");
    const GgufTensorInfo* output_t = gguf_.FindTensor("output.weight");
    if (!embd_t) return {};

    auto forward = [&](int32_t token, int pos) -> bool {
        // Embedding lookup row.
        const uint8_t* embd_data;
        size_t embd_size;
        if (!gguf_.TensorData(*embd_t, &embd_data, &embd_size)) return false;
        const GgmlTypeTraits etraits = GgmlTypeLookup(embd_t->ggml_type);
        if (!etraits.valid) return false;
        const size_t embd_row_bytes = static_cast<size_t>(n_embd_ / etraits.block_size) * etraits.type_size;
        if (static_cast<size_t>(token) * embd_row_bytes + embd_row_bytes > embd_size) return false;
        // Dequantize embedding row (small — one row).
        std::vector<float> x(n_embd_);
        {
            const uint8_t* row = embd_data + static_cast<size_t>(token) * embd_row_bytes;
            if (embd_t->ggml_type == 0) {
                std::memcpy(x.data(), row, n_embd_ * 4);
            } else if (embd_t->ggml_type == 1) {
                for (int i = 0; i < n_embd_; ++i) x[i] = F16ToF32(ReadU16(row + i * 2));
            } else if (embd_t->ggml_type != 2 && embd_t->ggml_type != 8) {
                // Quantized embedding row in any dequant-supported type.
                if (!DequantRowByType(embd_t->ggml_type, row, x.data(), n_embd_)) return false;
            } else {
                // Quantized embedding: dot with one-hot = readout per element is
                // block-coupled; dequantize the whole row blockwise.
                const int nb = n_embd_ / etraits.block_size;
                for (int b = 0; b < nb; ++b) {
                    // Reuse dot products against unit vectors blockwise is wasteful;
                    // instead decode per type here (Q4_0/Q8_0 covered).
                    if (embd_t->ggml_type == 2) {  // Q4_0
                        const uint8_t* w = row + b * 18;
                        const float d = F16ToF32(ReadU16(w));
                        const uint8_t* qs = w + 2;
                        for (int i = 0; i < 16; ++i) {
                            x[b * 32 + i] = ((qs[i] & 0x0F) - 8) * d;
                            x[b * 32 + 16 + i] = ((qs[i] >> 4) - 8) * d;
                        }
                    } else if (embd_t->ggml_type == 8) {  // Q8_0
                        const uint8_t* w = row + b * 34;
                        const float d = F16ToF32(ReadU16(w));
                        const int8_t* qs = reinterpret_cast<const int8_t*>(w + 2);
                        for (int i = 0; i < 32; ++i) x[b * 32 + i] = qs[i] * d;
                    } else {
                        return false;
                    }
                }
            }
        }

        std::vector<float> xb(n_embd_);
        for (int l = 0; l < n_layer_; ++l) {
            const std::string lp = "blk." + std::to_string(l) + ".";
            // --- Attention ---
            RmsNorm(xb.data(), x.data(), impl_->attn_norm[l].data(), n_embd_, rms_norm_eps_);
            const GgufTensorInfo* qw = gguf_.FindTensor(lp + "attn_q.weight");
            const GgufTensorInfo* kw = gguf_.FindTensor(lp + "attn_k.weight");
            const GgufTensorInfo* vw = gguf_.FindTensor(lp + "attn_v.weight");
            const GgufTensorInfo* ow = gguf_.FindTensor(lp + "attn_output.weight");
            if (!qw || !kw || !vw || !ow) return false;
            std::vector<float> q, k, v;
            if (!MatmulRows(&q, gguf_, *qw, xb.data(), n_embd_)) return false;
            if (!MatmulRows(&k, gguf_, *kw, xb.data(), n_embd_)) return false;
            if (!MatmulRows(&v, gguf_, *vw, xb.data(), n_embd_)) return false;

            // Optional attention biases (qwen2-family archs).
            auto add_bias = [](std::vector<float>* vec, const std::vector<float>& bias) {
                if (bias.size() == vec->size())
                    for (size_t i = 0; i < vec->size(); ++i) (*vec)[i] += bias[i];
            };
            add_bias(&q, impl_->attn_q_bias[l]);
            add_bias(&k, impl_->attn_k_bias[l]);
            add_bias(&v, impl_->attn_v_bias[l]);

            // RoPE on q and k per head — half-split pairing (ggml "normal"
            // mode): dim j pairs with j + head_dim/2. Verified against real
            // qwen2 inference: adjacent pairing yields degenerate logits,
            // half-split reproduces the correct continuation.
            auto rope = [&](float* vec, int heads) {
                const int half = head_dim / 2;
                for (int h = 0; h < heads; ++h) {
                    float* base = vec + static_cast<size_t>(h) * head_dim;
                    for (int j = 0; j < half; ++j) {
                        const float freq = 1.0f / std::pow(rope_freq_base_, static_cast<float>(2 * j) / head_dim);
                        const float ang = pos * freq;
                        const float c = std::cos(ang), s = std::sin(ang);
                        const float v0 = base[j], v1 = base[j + half];
                        base[j] = v0 * c - v1 * s;
                        base[j + half] = v0 * s + v1 * c;
                    }
                }
            };
            rope(q.data(), n_head_);
            rope(k.data(), n_head_kv_);

            // Append to KV cache.
            float* kcache = impl_->key_cache[l].data() + static_cast<size_t>(pos) * kv_dim;
            float* vcache = impl_->value_cache[l].data() + static_cast<size_t>(pos) * kv_dim;
            std::memcpy(kcache, k.data(), kv_dim * 4);
            std::memcpy(vcache, v.data(), kv_dim * 4);

            // Multi-head attention with GQA grouping.
            std::vector<float> attn_out(n_embd_, 0.0f);
            const float scale = 1.0f / std::sqrt(static_cast<float>(head_dim));
            std::vector<float> scores(pos + 1);
            for (int h = 0; h < n_head_; ++h) {
                const int kvh = h * n_head_kv_ / n_head_;
                const float* qv = q.data() + static_cast<size_t>(h) * head_dim;
                for (int t = 0; t <= pos; ++t) {
                    const float* kv = impl_->key_cache[l].data() + static_cast<size_t>(t) * kv_dim + static_cast<size_t>(kvh) * head_dim;
                    float dot = 0;
                    for (int i = 0; i < head_dim; ++i) dot += qv[i] * kv[i];
                    scores[t] = dot * scale;
                }
                Softmax(scores.data(), pos + 1);
                float* out_head = attn_out.data() + static_cast<size_t>(h) * head_dim;
                for (int t = 0; t <= pos; ++t) {
                    const float* vv = impl_->value_cache[l].data() + static_cast<size_t>(t) * kv_dim + static_cast<size_t>(kvh) * head_dim;
                    const float w = scores[t];
                    for (int i = 0; i < head_dim; ++i) out_head[i] += w * vv[i];
                }
            }
            std::vector<float> proj;
            if (!MatmulRows(&proj, gguf_, *ow, attn_out.data(), n_embd_)) return false;
            for (int i = 0; i < n_embd_; ++i) x[i] += proj[i];

            // --- FFN (SwiGLU) ---
            RmsNorm(xb.data(), x.data(), impl_->ffn_norm[l].data(), n_embd_, rms_norm_eps_);
            const GgufTensorInfo* gw = gguf_.FindTensor(lp + "ffn_gate.weight");
            const GgufTensorInfo* uw = gguf_.FindTensor(lp + "ffn_up.weight");
            const GgufTensorInfo* dw = gguf_.FindTensor(lp + "ffn_down.weight");
            if (!gw || !uw || !dw) return false;
            std::vector<float> gate, up;
            if (!MatmulRows(&gate, gguf_, *gw, xb.data(), n_embd_)) return false;
            if (!MatmulRows(&up, gguf_, *uw, xb.data(), n_embd_)) return false;
            std::vector<float> hidden(n_ff_);
            for (int i = 0; i < n_ff_; ++i) {
                const float g = gate[i];
                hidden[i] = (g / (1.0f + std::exp(-g))) * up[i];  // silu(gate) * up
            }
            std::vector<float> ffn_out;
            if (!MatmulRows(&ffn_out, gguf_, *dw, hidden.data(), n_ff_)) return false;
            for (int i = 0; i < n_embd_; ++i) x[i] += ffn_out[i];
        }

        // Final norm + output projection.
        RmsNorm(xb.data(), x.data(), impl_->output_norm.data(), n_embd_, rms_norm_eps_);
        if (output_t) {
            if (!MatmulRows(&logits, gguf_, *output_t, xb.data(), n_embd_)) return false;
        } else {
            // Weight tying: use embedding matrix as output projection.
            if (!MatmulRows(&logits, gguf_, *embd_t, xb.data(), n_embd_)) return false;
        }
        return true;
    };

    auto sample = [&](std::vector<float>& lg) -> int32_t {
        if (options.temperature <= 1e-5f) {
            return static_cast<int32_t>(std::max_element(lg.begin(), lg.end()) - lg.begin());
        }
        for (float& v : lg) v /= options.temperature;
        Softmax(lg.data(), static_cast<int>(lg.size()));
        // top-k filter then top-p nucleus.
        std::vector<int> idx(lg.size());
        for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<int>(i);
        std::partial_sort(idx.begin(), idx.begin() + std::min<int>(options.top_k, (int)idx.size()), idx.end(),
                          [&](int a, int b) { return lg[a] > lg[b]; });
        float cumulative = 0;
        std::vector<std::pair<int, float>> pool;
        const int kmax = std::min<int>(options.top_k, (int)idx.size());
        for (int i = 0; i < kmax; ++i) {
            cumulative += lg[idx[i]];
            pool.emplace_back(idx[i], lg[idx[i]]);
            if (cumulative >= options.top_p) break;
        }
        std::uniform_real_distribution<float> dist(0.0f, cumulative);
        float pick = dist(rng);
        for (const auto& [id, p] : pool) {
            pick -= p;
            if (pick <= 0) return id;
        }
        return pool.empty() ? tokenizer_.EosToken() : pool.back().first;
    };

    // Prefill: forward every prompt token; the last step's logits seed the
    // first sampled token.
    for (size_t p = 0; p < tokens.size(); ++p) {
        if (!forward(tokens[p], static_cast<int>(p))) return output;
    }
    int pos = static_cast<int>(tokens.size());
    next_token = sample(logits);

    while (generated < options.max_tokens && pos < n_ctx_) {
        if (next_token == tokenizer_.EosToken()) break;
        bool stop = false;
        for (int32_t st : options.stop_tokens) if (st == next_token) stop = true;
        if (stop) break;
        const std::string piece = tokenizer_.Decode({next_token});
        output += piece;
        if (options.on_token && !options.on_token(next_token, piece)) break;
        if (!forward(next_token, pos)) break;
        ++pos;
        ++generated;
        next_token = sample(logits);
    }
    return output;
}

std::string LlmEngine::Chat(const std::string& user_message, const LlmGenerateOptions& options,
                            const std::string& system_message) {
    if (!loaded_) return {};
    auto find_token = [&](const std::string& text) -> int32_t {
        for (size_t i = 0; i < tokenizer_.Tokens().size(); ++i)
            if (tokenizer_.Tokens()[i] == text) return static_cast<int32_t>(i);
        return -1;
    };
    const int32_t im_start = find_token("<|im_start|>");
    const int32_t im_end = find_token("<|im_end|>");
    if (im_start < 0 || im_end < 0) {
        // No chat markup in vocab — raw completion fallback.
        return Generate(user_message, options);
    }
    // Splice special tokens as ids — Encode() cannot produce them from text.
    std::vector<int32_t> ids;
    auto append_text = [&](const std::string& s) {
        const auto part = tokenizer_.Encode(s, false);
        ids.insert(ids.end(), part.begin(), part.end());
    };
    ids.push_back(im_start);
    append_text("system\n" + system_message);
    ids.push_back(im_end);
    append_text("\n");
    ids.push_back(im_start);
    append_text("user\n" + user_message);
    ids.push_back(im_end);
    append_text("\n");
    ids.push_back(im_start);
    append_text("assistant\n");

    LlmGenerateOptions opts = options;
    opts.stop_tokens.push_back(im_end);
    return GenerateTokens(ids, opts);
}

}  // namespace XER::AI::Llm