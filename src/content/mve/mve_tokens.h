#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace XER::MVE::detail {

// The GPT-2 and CLIP vocabulary formats both encode bytes as printable
// code points. The decoded vector is indexed by the model's token IDs.
bool ReadVocabulary(const std::string& path, std::vector<std::string>& tokens,
                    int64_t& end, std::string* error);
bool DecodePiece(std::string_view piece, std::string& bytes);
bool ReadTokenFile(const std::string& path, std::string& data, std::string* error);

// Reject malformed UTF-8. Only a truncated caption may drop an incomplete
// final character when the token budget runs out.
bool FinishUtf8(std::string& text, bool truncated);

}  // namespace XER::MVE::detail
