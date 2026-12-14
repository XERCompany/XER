#pragma once

// BPE tokenizer loading its vocabulary straight from GGUF metadata
// (tokenizer.ggml.tokens / .scores / merges / token_type). Implements
// the LLaMA-family encoding path: byte-level alphabet, greedy merge by
// rank, special-token passthrough.

#include <cstdint>
#include <string>
#include <vector>

namespace XER::AI::Llm {

class GgufFile;

class BpeTokenizer {
public:
    // Loads vocab/merges/special ids from a parsed GGUF file.
    bool Load(const GgufFile& gguf, std::string* error_out = nullptr);
    bool IsLoaded() const { return loaded_; }

    std::vector<int32_t> Encode(const std::string& text, bool add_bos = true) const;
    std::string Decode(const std::vector<int32_t>& tokens) const;
    std::string TokenText(int32_t token) const;

    int32_t BosToken() const { return bos_token_; }
    int32_t EosToken() const { return eos_token_; }
    int32_t VocabSize() const { return static_cast<int32_t>(tokens_.size()); }
    const std::vector<std::string>& Tokens() const { return tokens_; }

private:
    bool loaded_ = false;
    bool byte_level_ = false;  // gpt2-style byte-to-unicode pieces
    std::vector<std::string> tokens_;     // token id -> text
    std::vector<float> scores_;           // token id -> merge priority score
    std::vector<int32_t> token_types_;    // 1=normal 2=unknown 3=control 4=byte...
    int32_t bos_token_ = 1;
    int32_t eos_token_ = 2;
};

}  // namespace XER::AI::Llm
