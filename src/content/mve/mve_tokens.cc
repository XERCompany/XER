#include "mve_tokens.h"

#include "node_graph/node_graph_json.h"

#include <cmath>
#include <filesystem>
#include <fstream>

namespace XER::MVE::detail {

static bool Fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}

// GPT-2 represents each original byte by one printable Unicode code point.
// A UTF-8 character can span several tokens. Decode the bytes first and
// validate the concatenated caption only when generation finishes.
bool DecodePiece(std::string_view piece, std::string& bytes) {
    if (piece.empty() || piece.size() > 1024) return false;
    for (size_t i = 0; i < piece.size(); ++i) {
        unsigned cp = static_cast<unsigned char>(piece[i]);
        if (cp >= 128) {
            if (cp < 0xc2 || cp > 0xc5 || ++i == piece.size()) return false;
            const unsigned low = static_cast<unsigned char>(piece[i]);
            if ((low & 0xc0) != 0x80) return false;
            cp = ((cp & 31) << 6) | (low & 63);
        }
        if (cp >= 256 && cp <= 288) cp -= 256;
        else if (cp >= 289 && cp <= 322) cp = cp - 289 + 127;
        else if (cp == 323) cp = 173;
        else if (cp < 33 || (cp >= 127 && cp <= 160) || cp == 173 || cp > 255) return false;
        bytes.push_back(static_cast<char>(cp));
    }
    return true;
}

bool ReadTokenFile(const std::string& path, std::string& data, std::string* error) {
    std::ifstream file(std::filesystem::path(std::u8string(path.begin(), path.end())),
                       std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size <= 0 || size > 8 * 1024 * 1024)
        return Fail(error, "missing, empty or oversized token file");
    data.assign(static_cast<size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size())))
        return Fail(error, "could not read token file");
    return true;
}

bool ReadVocabulary(const std::string& path, std::vector<std::string>& tokens,
                    int64_t& end, std::string* error) {
    std::string data;
    if (!ReadTokenFile(path, data, error)) return false;
    end = -1;
    NodeGraph::Json json;
    if (!NodeGraph::Json::Parse(data, &json) || !json.IsObject() ||
        json.AsObject().size() < 2 || json.AsObject().size() > 131072)
        return Fail(error, "expected a byte-level vocabulary object with 2 to 131072 entries");
    tokens.assign(json.AsObject().size(), std::string{});
    for (const auto& [piece, id] : json.AsObject()) {
        const double value = id.AsNumber(-1);
        if (!(value >= 0 && value < static_cast<double>(tokens.size())) || value != std::floor(value))
            return Fail(error, "token vocabulary IDs must be consecutive integers starting at zero");
        const size_t index = static_cast<size_t>(value);
        if (!tokens[index].empty() || !DecodePiece(piece, tokens[index]))
            return Fail(error, "invalid byte-level token or duplicate vocabulary ID");
        if (piece == "<|endoftext|>") end = static_cast<int64_t>(index);
    }
    return end >= 0 || Fail(error, "token vocabulary lacks <|endoftext|>");
}

// If generation stops between tokens of a multi-byte character, drop only
// that incomplete suffix. Reject overlong encodings, surrogates and bad bytes.
bool FinishUtf8(std::string& text, bool truncated) {
    for (size_t i = 0; i < text.size();) {
        const unsigned lead = static_cast<unsigned char>(text[i]);
        if (lead < 128) {
            ++i;
            continue;
        }
        if (lead < 0xc2 || lead > 0xf4) return false;
        const size_t count = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        for (size_t j = 1; j < count; ++j) {
            if (i + j == text.size()) {
                if (!truncated) return false;
                text.resize(i);
                return true;
            }
            const unsigned byte = static_cast<unsigned char>(text[i + j]);
            if ((byte & 0xc0) != 0x80) return false;
            if (j == 1 && ((lead == 0xe0 && byte < 0xa0) || (lead == 0xed && byte >= 0xa0) ||
                           (lead == 0xf0 && byte < 0x90) || (lead == 0xf4 && byte >= 0x90))) return false;
        }
        i += count;
    }
    return true;
}

}  // namespace XER::MVE::detail
