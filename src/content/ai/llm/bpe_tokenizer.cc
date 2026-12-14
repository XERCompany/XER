#include "bpe_tokenizer.h"

#include "gguf_reader.h"

#include <unordered_map>

namespace XER::AI::Llm {

namespace {

// Decode one UTF-8 codepoint starting at s[i]; returns replacement char
// bytes verbatim on malformed input. Advances i past the sequence.
uint32_t Utf8Next(const std::string& s, size_t& i) {
    const uint8_t c = static_cast<uint8_t>(s[i]);
    if (c < 0x80) { ++i; return c; }
    int len = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
    else { ++i; return 0xFFFD; }
    if (i + len > s.size()) { i = s.size(); return 0xFFFD; }
    for (int k = 1; k < len; ++k) {
        cp = (cp << 6) | (static_cast<uint8_t>(s[i + k]) & 0x3F);
    }
    i += len;
    return cp;
}

std::string Utf8Encode(uint32_t cp) {
    std::string out;
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

}  // namespace

bool BpeTokenizer::Load(const GgufFile& gguf, std::string* error_out) {
    const GgufValue* tokens = gguf.Find("tokenizer.ggml.tokens");
    if (!tokens || tokens->type != GgufValueType::kArray) {
        if (error_out) *error_out = "tokenizer.ggml.tokens missing";
        return false;
    }
    tokens_.reserve(tokens->array.size());
    for (const GgufValue& v : tokens->array) tokens_.push_back(v.str);

    if (const GgufValue* scores = gguf.Find("tokenizer.ggml.scores")) {
        for (const GgufValue& v : scores->array) scores_.push_back(static_cast<float>(v.f64));
    }
    if (scores_.size() != tokens_.size()) {
        scores_.assign(tokens_.size(), 0.0f);
    }
    if (const GgufValue* types = gguf.Find("tokenizer.ggml.token_type")) {
        for (const GgufValue& v : types->array) token_types_.push_back(static_cast<int32_t>(v.i64));
    }
    if (token_types_.size() != tokens_.size()) {
        token_types_.assign(tokens_.size(), 1);
    }
    bos_token_ = static_cast<int32_t>(gguf.GetInt("tokenizer.ggml.bos_token_id", 1));
    eos_token_ = static_cast<int32_t>(gguf.GetInt("tokenizer.ggml.eos_token_id", 2));
    // Byte-level BPE families (gpt2-style: qwen2, gpt, codex) store pieces
    // with the byte-to-unicode mapping; decode must invert it.
    const std::string model = gguf.GetString("tokenizer.ggml.model");
    byte_level_ = model == "gpt2";
    loaded_ = true;
    return true;
}

std::vector<int32_t> BpeTokenizer::Encode(const std::string& text, bool add_bos) const {
    std::vector<int32_t> out;
    if (!loaded_) return out;
    std::unordered_map<std::string, int32_t> id_of;
    id_of.reserve(tokens_.size() * 2);
    for (size_t i = 0; i < tokens_.size(); ++i) {
        id_of.emplace(tokens_[i], static_cast<int32_t>(i));
    }

    // Byte-level BPE: map raw input bytes through the GPT-2 byte-to-unicode
    // table first, so seeding matches how pieces are stored in the vocab.
    std::string work;
    if (byte_level_) {
        for (uint8_t b : text) {
            const bool printable = (b >= 33 && b <= 126) || (b >= 161 && b <= 172) || b >= 174;
            if (printable) {
                work += static_cast<char>(b);
            } else {
                int n;
                if (b <= 32) n = b;
                else if (b >= 127 && b <= 160) n = 33 + (b - 127);
                else n = 67;  // 173
                work += Utf8Encode(256 + n);
            }
        }
    } else {
        work = text;
    }

    // Seed: split into UTF-8 codepoints, each mapped to its single-char
    // token or the byte-fallback sequence (llama vocabs carry <0xXX>).
    struct Piece { std::string text; int32_t id; };
    std::vector<Piece> pieces;
    size_t pos = 0;
    while (pos < work.size()) {
        const uint32_t cp = Utf8Next(work, pos);
        const std::string ch = Utf8Encode(cp);
        auto it = id_of.find(ch);
        if (it != id_of.end()) {
            pieces.push_back({ch, it->second});
        } else {
            // Byte fallback.
            for (char b : ch) {
                char hex[8];
                snprintf(hex, sizeof(hex), "<0x%02X>", static_cast<uint8_t>(b));
                auto bit = id_of.find(hex);
                if (bit != id_of.end()) {
                    pieces.push_back({hex, bit->second});
                }
                // else: skip silently — vocab without byte coverage
            }
        }
    }

    // Merge sweep: repeatedly fuse the highest-scoring adjacent pair whose
    // concatenation exists in the vocab.
    while (pieces.size() > 1) {
        float best_score = -1e30f;
        size_t best_at = pieces.size();
        int32_t best_id = -1;
        for (size_t i = 0; i + 1 < pieces.size(); ++i) {
            const std::string merged = pieces[i].text + pieces[i + 1].text;
            auto it = id_of.find(merged);
            if (it == id_of.end()) continue;
            const int32_t id = it->second;
            const float score = scores_[id];
            if (score > best_score) {
                best_score = score;
                best_at = i;
                best_id = id;
            }
        }
        if (best_id < 0) break;
        pieces[best_at].text += pieces[best_at + 1].text;
        pieces[best_at].id = best_id;
        pieces.erase(pieces.begin() + best_at + 1);
    }

    if (add_bos && bos_token_ >= 0) out.push_back(bos_token_);
    for (const Piece& p : pieces) out.push_back(p.id);
    return out;
}

std::string BpeTokenizer::Decode(const std::vector<int32_t>& tokens) const {
    std::string out;
    for (int32_t t : tokens) {
        if (t < 0 || t >= static_cast<int32_t>(tokens_.size())) continue;
        const int32_t type = token_types_[t];
        if (type == 3 || type == 4) continue;  // control / user-defined: not emitted
        const std::string& piece = tokens_[t];
        // Byte-fallback pieces decode to raw bytes.
        if (piece.size() == 6 && piece[0] == '<' && piece[1] == '0' && piece[2] == 'x') {
            const int byte = std::stoi(piece.substr(3, 2), nullptr, 16);
            out += static_cast<char>(byte);
        } else {
            out += piece;
        }
    }
    if (byte_level_) {
        // Invert the GPT-2 byte-to-unicode table: codepoints U+0100..U+0143
        // encode the bytes that are not printable ASCII-ish.
        std::string bytes_out;
        size_t j = 0;
        while (j < out.size()) {
            uint32_t cp = 0;
            int len = 0;
            // minimal utf8 decode for the 2-byte range covering U+0100..U+0143
            const uint8_t c0 = static_cast<uint8_t>(out[j]);
            if (c0 < 0x80) { cp = c0; len = 1; }
            else if ((c0 & 0xE0) == 0xC0 && j + 1 < out.size()) {
                cp = ((c0 & 0x1F) << 6) | (static_cast<uint8_t>(out[j + 1]) & 0x3F);
                len = 2;
            } else if ((c0 & 0xF0) == 0xE0 && j + 2 < out.size()) {
                cp = ((c0 & 0x0F) << 12) | ((static_cast<uint8_t>(out[j + 1]) & 0x3F) << 6) |
                     (static_cast<uint8_t>(out[j + 2]) & 0x3F);
                len = 3;
            } else { cp = c0; len = 1; }
            int byte_val = -1;
            if (cp >= 256 && cp <= 288) byte_val = static_cast<int>(cp - 256);          // bytes 0..32
            else if (cp >= 289 && cp <= 322) byte_val = 127 + static_cast<int>(cp - 289);  // bytes 127..160
            else if (cp == 323) byte_val = 173;
            if (byte_val >= 0) {
                bytes_out += static_cast<char>(byte_val);
            } else {
                bytes_out.append(out, j, len);
            }
            j += len;
        }
        out = bytes_out;
    }
    // Sentencepiece convention: the leading space marker U+2581 becomes a space.
    std::string cleaned;
    size_t i = 0;
    while (i < out.size()) {
        if (i + 3 <= out.size() && static_cast<uint8_t>(out[i]) == 0xE2 &&
            static_cast<uint8_t>(out[i + 1]) == 0x96 && static_cast<uint8_t>(out[i + 2]) == 0x81) {
            cleaned += ' ';
            i += 3;
        } else {
            cleaned += out[i++];
        }
    }
    return cleaned;
}

std::string BpeTokenizer::TokenText(int32_t token) const {
    if (token < 0 || token >= static_cast<int32_t>(tokens_.size())) return "";
    return tokens_[token];
}

}  // namespace XER::AI::Llm
