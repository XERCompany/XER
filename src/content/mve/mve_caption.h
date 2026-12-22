#pragma once

#include "mve_image_model.h"

#include <memory>
#include <string>
#include <vector>

namespace XER::MVE {

struct CaptionResult {
    std::string text;               // UTF-8, with no start/end markers
    int token_count = 0;            // generated tokens excluding the end marker
    bool truncated = false;         // reached the limit before end of text
    std::string error;

    static CaptionResult Failure(const std::string& message) {
        return {{}, 0, false, message};
    }
};

// A local ViT image encoder and a separate GPT-2 decoder without past-key
// inputs. Each instance owns its sessions and runs on one thread at a time.
class ImageCaptioner {
public:
    static std::unique_ptr<ImageCaptioner> Open(const std::string& encoder,
        const std::string& decoder, const std::string& vocabulary,
        const InferenceOptions& inference = {}, std::string* error = nullptr);

    // Greedy generation with a bounded token budget (1..64).
    CaptionResult Describe(const RgbaImage& image, int max_tokens = 24);

    const ProviderReport& EncoderProvider() const { return encoder_.Providers(); }
    const ProviderReport& DecoderProvider() const { return decoder_.Providers(); }

private:
    ImageCaptioner() = default;
    ImageModel encoder_;
    AI::Onnx::Session decoder_;
    std::vector<std::string> tokens_;
    int64_t end_token_ = -1;
};

}  // namespace XER::MVE
