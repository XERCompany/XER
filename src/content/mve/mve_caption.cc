#include "mve_caption.h"

#include "mve_tokens.h"

#include <algorithm>
#include <cmath>

namespace XER::MVE {
namespace {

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
    if (!detail::ReadVocabulary(vocabulary, model->tokens_, model->end_token_, error)) return {};
    ImageModelOptions options;
    options.mean.fill(0.5f);
    options.stddev.fill(0.5f);
    options.output = "last_hidden_state";
    options.dynamic_width = options.dynamic_height = 224;
    if (!model->encoder_.Load(encoder, inference, options, error) ||
        !model->decoder_.LoadWithOptions(decoder, inference, error)) return {};
    if (!DecoderContract(model->decoder_)) {
        if (error) *error = "expected a GPT-2 decoder with input_ids, encoder_hidden_states and logits";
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
    if (!detail::FinishUtf8(result.text, result.truncated))
        return CaptionResult::Failure("invalid UTF-8 in generated caption");
    return result;
}

}  // namespace XER::MVE
