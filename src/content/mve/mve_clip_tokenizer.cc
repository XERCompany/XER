#include "mve_clip_tokenizer.h"

#include "mve_tokens.h"

#include <algorithm>
#include <sstream>
#include <utility>

namespace XER::MVE::detail {
namespace {

uint64_t Pair(int64_t a, int64_t b) {
    return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
}

enum class Kind { Space, Letter, Digit, Symbol };

// The standalone scanner has no locale dependency. Normalize common Latin
// and Cyrillic capitals, preserving UTF-8 bytes for other scripts.
Kind Normalize(std::string& s, size_t& pos) {
    const size_t first = pos;
    unsigned c = static_cast<unsigned char>(s[pos++]);
    if (c < 128) {
        if (c == ' ' || (c >= '\t' && c <= '\r')) return Kind::Space;
        if (c >= '0' && c <= '9') return Kind::Digit;
        if (c >= 'A' && c <= 'Z') s[first] = static_cast<char>(c += 32);
        return c >= 'a' && c <= 'z' ? Kind::Letter : Kind::Symbol;
    }
    // FinishUtf8 checked all code points before this pass.
    const int n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    c &= 0x7f >> (n + 1);
    for (int i = 0; i < n; ++i) c = (c << 6) | (s[pos++] & 63);
    if (c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) ||
        c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000) return Kind::Space;
    if ((c >= 0xc0 && c <= 0xde && c != 0xd7) || (c >= 0x410 && c <= 0x42f)) c += 32;
    else if (c >= 0x400 && c <= 0x40f) c += 80;
    if (n == 1) {
        s[first] = static_cast<char>(0xc0 | (c >> 6));
        s[first + 1] = static_cast<char>(0x80 | (c & 63));
    }
    if (c >= 0xff10 && c <= 0xff19) return Kind::Digit;
    if (c < 0xc0 || (c >= 0x2000 && c < 0x2c00) || (c >= 0x3000 && c <= 0x303f) ||
        (c >= 0x1f000 && c <= 0x1faff)) return Kind::Symbol;
    return Kind::Letter;
}

}  // namespace

std::string FoldText(std::string text) {
    if (!FinishUtf8(text, false)) return {};
    for (size_t pos = 0; pos < text.size();) Normalize(text, pos);
    return text;
}

bool ClipTokenizer::Load(const std::string& vocabulary, const std::string& merges, std::string* error) {
    if (error) error->clear();
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    ClipTokenizer next;
    std::vector<std::string> tokens;
    std::string data;
    if (!ReadVocabulary(vocabulary, tokens, next.end_, error) || !ReadTokenFile(merges, data, error)) return false;
    std::unordered_map<std::string, int64_t> ids;
    ids.reserve(tokens.size());
    for (size_t i = 0; i < tokens.size(); ++i) ids.emplace(std::move(tokens[i]), static_cast<int64_t>(i));
    const auto start = ids.find("<|startoftext|>");
    if (start == ids.end()) return fail("CLIP vocabulary lacks <|startoftext|>");
    next.start_ = start->second;
    for (size_t i = 0; i < next.bytes_.size(); ++i) {
        const std::string byte(1, static_cast<char>(i));
        const auto plain = ids.find(byte), last = ids.find(byte + "</w>");
        if (plain == ids.end() || last == ids.end()) return fail("incomplete CLIP byte alphabet");
        next.bytes_[i] = plain->second;
        next.final_[i] = last->second;
    }

    std::istringstream lines(std::move(data));
    std::string line;
    next.rules_.reserve(ids.size());
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || (next.rules_.empty() && line.starts_with("#version:"))) continue;
        const auto split = line.find(' ');
        std::string a, b;
        if (split == std::string::npos || !DecodePiece(std::string_view(line).substr(0, split), a) ||
            !DecodePiece(std::string_view(line).substr(split + 1), b))
            return fail("invalid CLIP merge rule");
        const auto left = ids.find(a), right = ids.find(b), output = ids.find(a + b);
        if (left == ids.end() || right == ids.end() || output == ids.end())
            return fail("CLIP merge does not match vocabulary");
        const Rule rule{next.rules_.size(), output->second};
        if (!next.rules_.emplace(Pair(left->second, right->second), rule).second)
            return fail("duplicate CLIP merge rule");
    }
    if (next.rules_.empty()) return fail("empty CLIP merge table");
    *this = std::move(next);
    return true;
}

bool ClipTokenizer::AppendWord(std::string_view word, std::vector<int64_t>& tokens) const {
    if (word.empty() || word.size() > 512) return false;
    std::vector<int64_t> pieces;
    pieces.reserve(word.size());
    for (unsigned char byte : word) pieces.push_back(bytes_[byte]);
    pieces.back() = final_[static_cast<unsigned char>(word.back())];

    // Apply the lowest-ranked pair to all non-overlapping occurrences
    // before choosing the next pair. A rank is independent of token ID.
    while (pieces.size() > 1) {
        auto best = rules_.end();
        for (size_t i = 1; i < pieces.size(); ++i) {
            auto it = rules_.find(Pair(pieces[i - 1], pieces[i]));
            if (it != rules_.end() && (best == rules_.end() || it->second.rank < best->second.rank)) best = it;
        }
        if (best == rules_.end()) break;
        size_t used = 0;
        for (size_t i = 0; i < pieces.size();) {
            if (i + 1 < pieces.size() && Pair(pieces[i], pieces[i + 1]) == best->first) {
                pieces[used++] = best->second.output;
                i += 2;
            } else {
                pieces[used++] = pieces[i++];
            }
        }
        pieces.resize(used);
    }
    tokens.insert(tokens.end(), pieces.begin(), pieces.end());
    return true;
}

std::vector<int64_t> ClipTokenizer::Encode(std::string_view text, size_t context, std::string* error) const {
    if (error) error->clear();
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return std::vector<int64_t>{};
    };
    if (start_ < 0 || context < 3 || context > 77) return fail("invalid CLIP tokenizer or context");
    if (text.empty() || text.size() > 4096) return fail("expected a CLIP prompt of 1 to 4096 bytes");
    std::string s(text);
    if (!FinishUtf8(s, false) || s.find('\0') != std::string::npos) return fail("invalid UTF-8 prompt");
    std::vector<Kind> kinds(s.size());
    for (size_t i = 0; i < s.size();) {
        const auto first = i;
        const auto kind = Normalize(s, i);
        std::fill(kinds.begin() + first, kinds.begin() + i, kind);
    }
    std::vector<int64_t> result{start_};
    for (size_t i = 0; i < s.size();) {
        const size_t first = i;
        const Kind kind = kinds[i++];
        if (kind == Kind::Space) continue;
        if (s[first] == '\'') {
            for (std::string_view suffix : {"s", "t", "re", "ve", "m", "ll", "d"}) {
                if (std::string_view(s).substr(i).starts_with(suffix)) {
                    i += suffix.size();
                    break;
                }
            }
        }
        if (i == first + 1) {
            // CLIP uses one token group per digit, even inside numbers.
            while (i < s.size() && kinds[i] == kind &&
                   (kind != Kind::Digit || (s[i] & 0xc0) == 0x80)) ++i;
        }
        if (!AppendWord(std::string_view(s).substr(first, i - first), result))
            return fail("CLIP word exceeds 512 bytes");
        if (result.size() >= context) return fail("prompt exceeds CLIP context length");
    }
    if (result.size() == 1) return fail("empty CLIP prompt");
    result.push_back(end_);
    return result;
}

}  // namespace XER::MVE::detail
