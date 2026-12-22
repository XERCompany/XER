#include "mve_caption.h"

#include "node_graph/node_graph_json.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace XER::MVE {
namespace {

bool Fail(std::string* error, const char* message) {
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

bool ReadVocabulary(const std::string& path, std::vector<std::string>& tokens,
                    int64_t& end, std::string* error) {
    std::ifstream file(std::filesystem::path(std::u8string(path.begin(), path.end())),
                       std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (!file || size <= 0 || size > 8 * 1024 * 1024)
        return Fail(error, "missing, empty or oversized caption vocabulary");
    std::string data(static_cast<size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(data.data(), static_cast<std::streamsize>(data.size())))
        return Fail(error, "could not read caption vocabulary");
    NodeGraph::Json json;
    if (!NodeGraph::Json::Parse(data, &json) || !json.IsObject() ||
        json.AsObject().size() < 2 || json.AsObject().size() > 131072)
        return Fail(error, "expected a GPT-2 vocabulary object with 2 to 131072 entries");
    tokens.resize(json.AsObject().size());
    for (const auto& [piece, id] : json.AsObject()) {
        const double value = id.AsNumber(-1);
        if (!(value >= 0 && value < static_cast<double>(tokens.size())) || value != std::floor(value))
            return Fail(error, "caption vocabulary IDs must be consecutive integers starting at zero");
        const size_t index = static_cast<size_t>(value);
        if (!tokens[index].empty() || !DecodePiece(piece, tokens[index]))
            return Fail(error, "invalid GPT-2 token or duplicate vocabulary ID");
        if (piece == "<|endoftext|>") end = static_cast<int64_t>(index);
    }
    return end >= 0 || Fail(error, "caption vocabulary lacks <|endoftext|>");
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

bool DecoderContract(const AI::Onnx::Session& decoder) {
    const auto& inputs = decoder.InputNames();
    const auto& outputs = decoder.OutputNames();
    if (inputs.size() != 2 || std::find(outputs.begin(), outputs.end(), "logits") == outputs.end())
        return false;
    for (size_t i = 0; i < inputs.size(); ++i) {
        const auto shape = decoder.InputDims(i);
        if (shape.empty() || shape[0] > 1) return false;
        if (inputs[i] == "input_ids") {
            if (shape.size() != 2 || shape[1] > 0) return false;
        } else if (inputs[i] == "encoder_hidden_states") {
            if (shape.size() != 3) return false;
        } else {
            return false;
        }
    }
    return true;
}

}  // namespace

std::unique_ptr<ImageCaptioner> ImageCaptioner::Open(const std::string& encoder,
        const std::string& decoder, const std::string& vocabulary,
        const InferenceOptions& inference, std::string* error) {
    if (error) error->clear();
    std::unique_ptr<ImageCaptioner> model(new ImageCaptioner);
    if (!ReadVocabulary(vocabulary, model->tokens_, model->end_token_, error)) return {};
    ImageModelOptions options;
    options.mean.fill(0.5f);
    options.stddev.fill(0.5f);
    options.output = "last_hidden_state";
    options.dynamic_width = options.dynamic_height = 224;
    if (!model->encoder_.Load(encoder, inference, options, error) ||
        !model->decoder_.LoadWithOptions(decoder, inference, error)) return {};
    if (!DecoderContract(model->decoder_)) {
        Fail(error, "expected a GPT-2 decoder with input_ids, encoder_hidden_states and logits");
        return {};
    }
    return model;
}

CaptionResult ImageCaptioner::Describe(const RgbaImage& image, int max_tokens) {
    if (max_tokens < 1 || max_tokens > 64)
        return CaptionResult::Failure("caption token limit must be between 1 and 64");
    std::string error;
    AI::Onnx::TensorView features;
    if (!encoder_.Run(image, features, &error)) return CaptionResult::Failure(error);
    if (features.dims.size() != 3 || features.dims[0] != 1 ||
        features.dims[1] > 4096 || features.dims[2] > 8192)
        return CaptionResult::Failure("expected image features [1,patches,hidden]");

    // The encoder owns the feature storage throughout the decoder loop.
    // Feed the full prefix each time, requesting only logits from ORT.
    std::vector<int64_t> ids{end_token_};
    CaptionResult result;
    const int64_t vocab = static_cast<int64_t>(tokens_.size());
    for (int step = 0; step < max_tokens; ++step) {
        const auto length = static_cast<int64_t>(ids.size());
        AI::Onnx::TensorView logits;
        if (!decoder_.RunOutput({{"input_ids", {1, length}, nullptr, ids.data()},
                                 {"encoder_hidden_states", features.dims, features.data}},
                                "logits", &logits, &error)) return CaptionResult::Failure(error);
        const auto& shape = logits.dims;
        if (!logits.data || shape.size() != 3 || shape[0] != 1 ||
            (shape[1] != length && shape[1] != 1) || shape[2] != vocab)
            return CaptionResult::Failure("caption logits must match the sequence and vocabulary");
        const float* scores = logits.data + (shape[1] - 1) * vocab;
        int64_t best = 0;
        for (int64_t i = 0; i < vocab; ++i) {
            if (!std::isfinite(scores[i])) return CaptionResult::Failure("non-finite caption score");
            if (scores[i] > scores[best]) best = i;
        }
        if (best == end_token_) break;
        ids.push_back(best);
        result.text += tokens_[static_cast<size_t>(best)];
        ++result.token_count;
    }
    result.truncated = result.token_count == max_tokens;
    if (!FinishUtf8(result.text, result.truncated))
        return CaptionResult::Failure("invalid UTF-8 in generated caption");
    return result;
}

}  // namespace XER::MVE
