#pragma once

// LLM inference engine for GGUF transformer models (LLaMA architecture
// family: RMSNorm + RoPE + SwiGLU). CPU inference with quantized dot
// products computed directly on GGUF weight blocks — no full dequantization,
// so Q4/Q8 models keep their memory footprint.
//
// Pipeline: token embedding -> N x [attention with KV cache + FFN] ->
// final RMSNorm -> output projection -> logits -> sampling.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bpe_tokenizer.h"
#include "gguf_reader.h"

namespace XER::AI::Llm {

struct LlmGenerateOptions {
    int max_tokens = 128;
    float temperature = 0.8f;
    float top_p = 0.9f;
    int top_k = 40;
    uint64_t seed = 0;  // 0 = nondeterministic
    std::vector<int32_t> stop_tokens;
    // Per-token callback; return false to abort generation.
    std::function<bool(int32_t token, const std::string& text_piece)> on_token;
};

struct LlmModelInfo {
    std::string architecture;
    int64_t context_length = 0;
    int64_t embedding_dim = 0;
    int64_t layer_count = 0;
    int64_t head_count = 0;
    int64_t head_count_kv = 0;
    int64_t vocab_size = 0;
};

class LlmEngine {
public:
    LlmEngine();
    ~LlmEngine();
    // Load a GGUF transformer model. Currently supports the llama-family
    // tensor layout (llama/mistral/qwen2-compatible naming).
    bool Load(const std::string& path, std::string* error_out = nullptr);
    bool IsLoaded() const { return loaded_; }
    const LlmModelInfo& Info() const { return info_; }
    const BpeTokenizer& Tokenizer() const { return tokenizer_; }

    // Generate continuation tokens for the prompt. Returns the decoded text.
    std::string Generate(const std::string& prompt, const LlmGenerateOptions& options = {});

    // Generation from pre-tokenized input — for callers that splice special
    // tokens (chat markup) into the stream themselves.
    std::string GenerateTokens(const std::vector<int32_t>& tokens, const LlmGenerateOptions& options = {});

    // ChatML-wrapped chat completion for instruct models (qwen2/llama3
    // family): builds <|im_start|>user ... <|im_end|> <|im_start|>assistant
    // and stops at the model's end-of-turn token. Returns assistant text.
    std::string Chat(const std::string& user_message, const LlmGenerateOptions& options = {},
                     const std::string& system_message = "You are a helpful assistant.");

private:
    bool loaded_ = false;
    GgufFile gguf_;
    BpeTokenizer tokenizer_;
    LlmModelInfo info_;

    // Hyperparameters.
    int n_layer_ = 0, n_embd_ = 0, n_head_ = 0, n_head_kv_ = 0, n_ctx_ = 0;
    int n_ff_ = 0, n_vocab_ = 0;
    float rope_freq_base_ = 10000.0f;
    float rms_norm_eps_ = 1e-5f;

    // Dequantized-as-needed weight accessors are backed by the GGUF image.
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::AI::Llm
