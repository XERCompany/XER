#include "mve_wordpiece.h"

#include "mve_tokens.h"

#include <utility>

namespace XER::MVE::detail {
namespace {

bool Punctuation(uint32_t cp) {
    if (cp < 128) {
        return (cp >= '!' && cp <= '/') || (cp >= ':' && cp <= '@') ||
               (cp >= '[' && cp <= '`') || (cp >= '{' && cp <= '~');
    }
    return (cp >= 0x2000 && cp <= 0x206f) || (cp >= 0x3000 && cp <= 0x303f);
}

bool Whitespace(uint32_t cp) {
    return cp == ' ' || (cp >= '\t' && cp <= '\r') || cp == 0xa0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200a) || cp == 0x2028 || cp == 0x2029 ||
           cp == 0x202f || cp == 0x205f || cp == 0x3000;
}

// Decode one code point from input validated by FinishUtf8 and append it
// lowercased. ASCII, Latin-1 capitals and Cyrillic capitals fold; other
// scripts pass through unchanged.
size_t DecodeFolded(std::string_view s, size_t pos, std::string& out) {
    const size_t first = out.size();
    unsigned c = static_cast<unsigned char>(s[pos]);
    size_t length = 1;
    uint32_t cp = c;
    if (c >= 128) {
        const int n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        cp = c & (0x7f >> (n + 1));
        for (int i = 0; i < n; ++i) cp = (cp << 6) | (s[pos + 1 + i] & 63);
        length = n + 1;
    }
    if (cp >= 'A' && cp <= 'Z') cp += 32;
    else if ((cp >= 0xc0 && cp <= 0xde && cp != 0xd7) || (cp >= 0x410 && cp <= 0x42f)) cp += 32;
    else if (cp >= 0x400 && cp <= 0x40f) cp += 80;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xc0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xe0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 63));
        out += static_cast<char>(0x80 | (cp & 63));
    } else {
        out += static_cast<char>(0xf0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 63));
        out += static_cast<char>(0x80 | ((cp >> 6) & 63));
        out += static_cast<char>(0x80 | (cp & 63));
    }
    (void)first;
    return length;
}

uint32_t CodePoint(std::string_view s, size_t pos) {
    const unsigned c = static_cast<unsigned char>(s[pos]);
    if (c < 128) return c;
    const int n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    uint32_t cp = c & (0x7f >> (n + 1));
    for (int i = 0; i < n; ++i) cp = (cp << 6) | (s[pos + 1 + i] & 63);
    return cp;
}

}  // namespace

bool WordPieceTokenizer::Load(const std::string& path, std::string* error) {
    if (error) error->clear();
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    std::string data;
    if (!ReadTokenFile(path, data, error)) return false;
    WordPieceTokenizer next;
    int64_t index = 0;
    for (size_t pos = 0; pos <= data.size(); ++index) {
        const size_t end = data.find('\n', pos);
        const std::string_view view(data);
        std::string_view line = view.substr(pos, end == std::string::npos ? data.size() - pos : end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        pos = end == std::string::npos ? data.size() + 1 : end + 1;
        if (line.empty()) {
            if (pos > data.size()) break;
            continue;
        }
        const std::string piece(line);
        if (!next.pieces_.emplace(piece, index).second) return fail("duplicate WordPiece vocabulary entry");
        if (piece == "[UNK]") next.unk_ = index;
        else if (piece == "[CLS]") next.cls_ = index;
        else if (piece == "[SEP]") next.sep_ = index;
        else if (piece == "[PAD]") next.pad_ = index;
        if (pos > data.size()) break;
    }
    if (next.pieces_.empty() || next.unk_ < 0 || next.cls_ < 0 || next.sep_ < 0)
        return fail("incomplete WordPiece control tokens");
    if (next.pad_ < 0) next.pad_ = next.unk_;  // padding is masked anyway
    *this = std::move(next);
    return true;
}

std::vector<int64_t> WordPieceTokenizer::EncodePhrases(std::string_view text, char separator,
                                                       std::vector<std::pair<size_t, size_t>>& spans,
                                                       size_t context, std::string* error) const {
    spans.clear();
    if (error) error->clear();
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return std::vector<int64_t>{};
    };
    if (!loaded() || context < 3 || context > 512) return fail("invalid WordPiece tokenizer or context");
    if (text.empty() || text.size() > 4096) return fail("expected a prompt of 1 to 4096 bytes");
    std::string s(text);
    if (!FinishUtf8(s, false) || s.find('\0') != std::string::npos) return fail("invalid UTF-8 prompt");

    // Basic tokenization: lowercase, split on whitespace, punctuation and the
    // phrase separator, then greedy longest-match-first per basic token.
    std::vector<int64_t> ids;
    std::pair<size_t, size_t> open{0, 0};
    bool phrase_open = false;
    auto close_phrase = [&] {
        if (phrase_open) {
            open.second = ids.size();
            if (open.first < open.second) spans.push_back(open);
            phrase_open = false;
        }
    };
    for (size_t pos = 0; pos < s.size();) {
        const uint32_t cp = CodePoint(s, pos);
        const size_t cp_len = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
        if (Whitespace(cp)) {
            pos += cp_len;
            continue;  // phrases span whitespace; only separators close them
        }
        if (cp == static_cast<unsigned char>(separator)) {
            // The separator tokenizes like punctuation but belongs to no
            // phrase: close the open one, emit the token, do not reopen.
            close_phrase();
            pos += cp_len;
            const auto it = pieces_.find(std::string(1, static_cast<char>(cp)));
            ids.push_back(it != pieces_.end() ? it->second : unk_);
            continue;
        }
        std::string folded;
        pos += DecodeFolded(s, pos, folded);
        const bool punct = Punctuation(cp);
        if (!punct) {
            // Continue the word while neither whitespace nor punctuation.
            while (pos < s.size()) {
                const uint32_t next_cp = CodePoint(s, pos);
                if (Whitespace(next_cp) || Punctuation(next_cp) ||
                    next_cp == static_cast<unsigned char>(separator)) break;
                pos += DecodeFolded(s, pos, folded);
            }
        }
        if (!phrase_open) {
            open.first = ids.size();
            phrase_open = true;
        }
        // Greedy longest-match-first; continuation pieces after the first.
        const size_t word_start = ids.size();
        size_t start = 0;
        bool covered = true;
        while (start < folded.size()) {
            size_t best = 0;
            int64_t id = -1;
            for (size_t length = std::min(folded.size() - start, size_t(64)); length; --length) {
                std::string piece;
                if (start) piece = "##";
                piece += folded.substr(start, length);
                const auto it = pieces_.find(piece);
                if (it != pieces_.end()) {
                    best = length;
                    id = it->second;
                    break;
                }
            }
            if (!best) {
                covered = false;
                break;
            }
            ids.push_back(id);
            start += best;
        }
        if (!covered) {
            // The reference tokenizer drops the whole word into one [UNK].
            ids.resize(word_start);
            ids.push_back(unk_);
        }
        if (ids.size() + 2 > context) return fail("prompt exceeds text encoder context length");
    }
    close_phrase();
    if (ids.empty()) return fail("empty prompt");
    return ids;
}

std::vector<int64_t> WordPieceTokenizer::Encode(std::string_view text, size_t context, std::string* error) const {
    std::vector<std::pair<size_t, size_t>> spans;
    // NUL can never appear in validated input, so no character closes a phrase.
    auto ids = EncodePhrases(text, '\0', spans, context, error);
    if (ids.empty()) return {};
    std::vector<int64_t> result{cls_};
    result.insert(result.end(), ids.begin(), ids.end());
    result.push_back(sep_);
    return result;
}

}  // namespace XER::MVE::detail
