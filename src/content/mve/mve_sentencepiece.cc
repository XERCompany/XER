#include "mve_sentencepiece.h"

#include "mve_tokens.h"

#include <cstring>
#include <utility>

namespace XER::MVE::detail {
namespace {

// Minimal protobuf wire reader for the SentencePiece model subset. Every
// field is fully consumed by Scan itself; callbacks only inspect values.
struct Wire {
    struct Field {
        uint64_t varint = 0;
        uint32_t fixed32 = 0;
        uint64_t fixed64 = 0;
        std::string_view bytes;
    };

    std::string_view data;
    size_t pos = 0;

    bool Varint(uint64_t& value) {
        value = 0;
        for (int shift = 0; shift < 64 && pos < data.size(); shift += 7) {
            const auto byte = static_cast<unsigned char>(data[pos++]);
            value |= static_cast<uint64_t>(byte & 127) << shift;
            if (!(byte & 128)) return true;
        }
        return false;
    }

    bool Bytes(std::string_view& out) {
        uint64_t length;
        if (!Varint(length) || length > data.size() - pos) return false;
        out = data.substr(pos, length);
        pos += length;
        return true;
    }

    template <typename T>
    bool Fixed(T& out) {
        if (data.size() - pos < sizeof(T)) return false;
        std::memcpy(&out, data.data() + pos, sizeof(T));
        pos += sizeof(T);
        return true;
    }

    // Invoke fn(field_number, wire_type, value) per field until the end.
    template <typename F>
    bool Scan(F&& fn) {
        while (pos < data.size()) {
            uint64_t tag;
            if (!Varint(tag)) return false;
            const auto number = static_cast<unsigned>(tag >> 3);
            const unsigned type = tag & 7;
            if (!number) return false;
            Field value;
            switch (type) {
                case 0:
                    if (!Varint(value.varint)) return false;
                    break;
                case 1:
                    if (!Fixed(value.fixed64)) return false;
                    break;
                case 2:
                    if (!Bytes(value.bytes)) return false;
                    break;
                case 5:
                    if (!Fixed(value.fixed32)) return false;
                    break;
                default:
                    return false;  // groups are deprecated and unused here
            }
            if (!fn(number, type, value)) return false;
        }
        return pos == data.size();
    }
};

enum PieceType : int64_t { kNormal = 1, kUnknown = 2, kControl = 3, kUserDefined = 4, kUnused = 5, kByte = 6 };

// Decode one UTF-8 code point from input validated by FinishUtf8.
size_t DecodeUtf8(std::string_view s, size_t pos, uint32_t& cp) {
    const unsigned c = static_cast<unsigned char>(s[pos]);
    if (c < 128) {
        cp = c;
        return 1;
    }
    const int n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    cp = c & (0x7f >> (n + 1));
    for (int i = 0; i < n; ++i) cp = (cp << 6) | (s[pos + 1 + i] & 63);
    return n + 1;
}

void AppendUtf8(uint32_t cp, std::string& out) {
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
}

bool UnicodeSpace(uint32_t cp) {
    return cp == 0xa0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200a) ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202f || cp == 0x205f || cp == 0x3000;
}

}  // namespace

bool SentencePieceTokenizer::Load(const std::string& path, std::string* error) {
    if (error) error->clear();
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    std::string data;
    if (!ReadTokenFile(path, data, error)) return false;

    int64_t model_type = 1;  // proto default UNIGRAM
    int64_t unk = -1, bos = -1, eos = -1, pad = -1;
    bool byte_fallback = false;
    bool add_dummy_prefix = true, remove_extra_whitespaces = true;
    bool saw_pieces = false, valid = true;

    struct Pending {
        std::string piece;
        float score = 0;
        int64_t type = kNormal;
    };
    std::vector<Pending> pieces;

    Wire wire{data};
    if (!wire.Scan([&](unsigned number, unsigned type, const Wire::Field& value) {
        if (type != 2) return true;  // skip unknown scalars
        if (number == 1) {
            saw_pieces = true;
            Pending pending;
            Wire piece_wire{value.bytes};
            if (!piece_wire.Scan([&](unsigned pn, unsigned pt, const Wire::Field& pv) {
                if (pn == 1 && pt == 2) pending.piece = pv.bytes;
                else if (pn == 2 && pt == 5) std::memcpy(&pending.score, &pv.fixed32, 4);
                else if (pn == 3 && pt == 0) pending.type = static_cast<int64_t>(pv.varint);
                return true;
            })) valid = false;
            pieces.push_back(std::move(pending));
        } else if (number == 2) {
            Wire trainer{value.bytes};
            if (!trainer.Scan([&](unsigned tn, unsigned tt, const Wire::Field& tv) {
                if (tt != 0) return true;
                const auto v = static_cast<int64_t>(tv.varint);
                switch (tn) {
                    case 3: model_type = v; break;
                    case 35: byte_fallback = v != 0; break;
                    case 40: unk = v; break;
                    case 41: bos = v; break;
                    case 42: eos = v; break;
                    case 43: pad = v; break;
                }
                return true;
            })) valid = false;
        } else if (number == 3) {
            Wire normalizer{value.bytes};
            if (!normalizer.Scan([&](unsigned nn, unsigned nt, const Wire::Field& nv) {
                if (nt != 0) return true;
                if (nn == 3) add_dummy_prefix = nv.varint != 0;
                if (nn == 4) remove_extra_whitespaces = nv.varint != 0;
                return true;
            })) valid = false;
        }
        return true;
    }) || !valid || !saw_pieces)
        return fail("invalid SentencePiece model wire format");
    if (model_type != 2) return fail("only BPE SentencePiece models are supported");
    const auto count = static_cast<int64_t>(pieces.size());
    if (!count || unk < 0 || unk >= count || bos < 0 || bos >= count ||
        eos < 0 || eos >= count || pad >= count)
        return fail("SentencePiece control IDs out of range");

    SentencePieceTokenizer next;
    next.unk_ = unk;
    next.bos_ = bos;
    next.eos_ = eos;
    next.pad_ = pad;
    next.add_dummy_prefix_ = add_dummy_prefix;
    next.remove_extra_whitespaces_ = remove_extra_whitespaces;
    bool normal = false;
    for (size_t i = 0; i < pieces.size(); ++i) {
        const auto& pending = pieces[i];
        if (pending.piece.empty()) return fail("empty SentencePiece piece");
        if (pending.type == kUnused || pending.type == kControl || pending.type == kUnknown) continue;
        if (pending.type == kByte) {
            // BYTE pieces are named "<0xNN>".
            if (pending.piece.size() == 6 && pending.piece.starts_with("<0x") && pending.piece.back() == '>') {
                auto hex = [](char c) {
                    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                };
                const int hi = hex(pending.piece[3]), lo = hex(pending.piece[4]);
                if (hi >= 0 && lo >= 0)
                    next.bytes_[static_cast<uint32_t>(hi * 16 + lo)] = static_cast<int64_t>(i);
            }
            continue;
        }
        normal = true;
        next.pieces_.emplace(pending.piece, Piece{static_cast<int64_t>(i), pending.score});
    }
    if (!normal) return fail("SentencePiece model has no normal pieces");
    if (byte_fallback && next.bytes_.size() != 256) return fail("incomplete SentencePiece byte alphabet");
    *this = std::move(next);
    return true;
}

std::vector<int64_t> SentencePieceTokenizer::Encode(std::string_view text, size_t context, std::string* error) const {
    if (error) error->clear();
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return std::vector<int64_t>{};
    };
    if (!loaded() || context < 3 || context > 512) return fail("invalid SentencePiece tokenizer or context");
    if (text.empty() || text.size() > 4096) return fail("expected a prompt of 1 to 4096 bytes");
    std::string s(text);
    if (!FinishUtf8(s, false) || s.find('\0') != std::string::npos) return fail("invalid UTF-8 prompt");

    // Light normalization subset: fold fullwidth ASCII and Unicode spaces,
    // collapse and trim whitespace. Case is preserved for the cased XLM-R family.
    std::string folded;
    folded.reserve(s.size());
    bool pending_space = false;
    for (size_t pos = 0; pos < s.size();) {
        uint32_t cp;
        pos += DecodeUtf8(s, pos, cp);
        if (cp >= 0xff01 && cp <= 0xff5e) cp -= 0xfee0;
        if (UnicodeSpace(cp)) cp = ' ';
        const bool space = cp == ' ' || (cp >= '\t' && cp <= '\r');
        if (space && remove_extra_whitespaces_) {
            if (!folded.empty()) pending_space = true;
            continue;
        }
        if (pending_space) {
            folded += ' ';
            pending_space = false;
        }
        AppendUtf8(space ? ' ' : cp, folded);
    }

    // Escape whitespace as U+2581 and split into single-character pieces.
    std::string input;
    if (add_dummy_prefix_) input = "\xe2\x96\x81";
    for (size_t pos = 0; pos < folded.size();) {
        uint32_t cp;
        pos += DecodeUtf8(folded, pos, cp);
        AppendUtf8(cp == ' ' ? 0x2581 : cp, input);
    }
    std::vector<std::string> chars;
    for (size_t pos = 0; pos < input.size();) {
        uint32_t cp;
        const size_t length = DecodeUtf8(input, pos, cp);
        chars.push_back(input.substr(pos, length));
        pos += length;
    }

    // Merge the highest-scoring adjacent pair, all non-overlapping occurrences
    // left to right, until no pair remains in the vocabulary. Piece order is
    // the training merge order and scores decrease along it, so a higher
    // score merges first and equal scores fall back to the earlier piece.
    while (chars.size() > 1) {
        float best_score = 0;
        int64_t best_id = 0;
        size_t best_at = chars.size();
        for (size_t i = 1; i < chars.size(); ++i) {
            const auto it = pieces_.find(chars[i - 1] + chars[i]);
            if (it == pieces_.end()) continue;
            if (best_at == chars.size() || it->second.score > best_score ||
                (it->second.score == best_score && it->second.id < best_id)) {
                best_score = it->second.score;
                best_id = it->second.id;
                best_at = i - 1;
            }
        }
        if (best_at == chars.size()) break;
        std::vector<std::string> merged;
        merged.reserve(chars.size());
        const std::string target = chars[best_at] + chars[best_at + 1];
        for (size_t i = 0; i < chars.size();) {
            if (i + 1 < chars.size() && chars[i] + chars[i + 1] == target) {
                merged.push_back(target);
                i += 2;
            } else {
                merged.push_back(std::move(chars[i++]));
            }
        }
        chars = std::move(merged);
    }

    std::vector<int64_t> result{bos_};
    bool unknown_open = false;
    for (const auto& piece : chars) {
        const auto it = pieces_.find(piece);
        if (it != pieces_.end()) {
            result.push_back(it->second.id);
            unknown_open = false;
            continue;
        }
        bool bytes = !bytes_.empty();
        if (bytes) {
            for (unsigned char byte : piece) bytes = bytes && bytes_.contains(byte);
        }
        if (bytes) {
            for (unsigned char byte : piece) result.push_back(bytes_.at(byte));
            unknown_open = false;
        } else if (!unknown_open) {
            // Consecutive unknown characters group into a single <unk>.
            result.push_back(unk_);
            unknown_open = true;
        }
    }
    if (result.size() == 1) return fail("empty prompt");
    result.push_back(eos_);
    if (result.size() > context) return fail("prompt exceeds text encoder context length");
    return result;
}

}  // namespace XER::MVE::detail
