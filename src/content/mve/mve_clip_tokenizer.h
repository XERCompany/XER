#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace XER::MVE::detail {

// Same UTF-8 case handling for gallery text and CLIP prompts.
std::string FoldText(std::string text);

// CLIP uses byte-level BPE with a distinct final byte at each word boundary.
// Token IDs and pair ranks come from one matching vocab.json and merges.txt.
class ClipTokenizer {
public:
    bool Load(const std::string& vocabulary, const std::string& merges, std::string* error);
    // Return unpadded IDs including the start and end markers.
    std::vector<int64_t> Encode(std::string_view text, size_t context, std::string* error) const;

private:
    struct Rule {
        size_t rank;
        int64_t output;
    };
    bool AppendWord(std::string_view word, std::vector<int64_t>& tokens) const;
    std::array<int64_t, 256> bytes_{}, final_{};
    int64_t start_ = -1, end_ = -1;
    std::unordered_map<uint64_t, Rule> rules_;
};

}  // namespace XER::MVE::detail
