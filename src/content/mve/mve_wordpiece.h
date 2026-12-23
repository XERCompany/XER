#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace XER::MVE::detail {

// WordPiece tokenizer for BERT-family text encoders such as the text tower
// of Grounding DINO (bert-base-uncased). The vocabulary is the plain-text
// vocab.txt format: one token per line, the line number is the token ID.
// Continuation pieces carry the "##" prefix.
//
// Encoding lowercases ASCII and common Latin/Cyrillic capitals for the
// uncased family, splits on whitespace and punctuation, then applies greedy
// longest-match-first per word. A word without a full cover maps to a single
// [UNK], matching the HuggingFace reference implementation.
class WordPieceTokenizer {
public:
    bool Load(const std::string& path, std::string* error);
    // Return unpadded IDs including the [CLS] and [SEP] markers.
    std::vector<int64_t> Encode(std::string_view text, size_t context, std::string* error) const;

    bool loaded() const { return cls_ >= 0; }
    int64_t pad_id() const { return pad_; }
    int64_t cls_id() const { return cls_; }
    int64_t sep_id() const { return sep_; }

    // Exposed for phrase-level scoring: tokenize without the markers,
    // reporting the [first,last) index span of every whitespace-separated
    // phrase within the returned token list. Phrases split at punctuation
    // only when the punctuation is one of the given ASCII separators.
    std::vector<int64_t> EncodePhrases(std::string_view text, char separator,
                                       std::vector<std::pair<size_t, size_t>>& spans,
                                       size_t context, std::string* error) const;

private:
    std::unordered_map<std::string, int64_t> pieces_;
    int64_t unk_ = -1, cls_ = -1, sep_ = -1, pad_ = -1;
};

}  // namespace XER::MVE::detail
