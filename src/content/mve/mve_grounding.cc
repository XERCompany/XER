#include "mve_grounding.h"

#include "mve_wordpiece.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <cstdio>

namespace XER::MVE {
namespace {

bool Fail(std::string* error, const char* reason) {
    if (error) *error = reason;
    return false;
}

float Sigmoid(float x) {
    return 1.f / (1.f + std::exp(-x));
}

}  // namespace

struct GroundingDino::Impl {
    AI::Onnx::Session session;
    detail::WordPieceTokenizer tokenizer;
    size_t context = 256;   // token positions fed to the text tower
    size_t width = 0;       // pred_logits token width, probed when static
    int input_w = 0, input_h = 0;
    bool use_mask = false;

    bool Validate(std::string* error) {
        const auto& inputs = session.InputNames();
        const auto& outputs = session.OutputNames();
        const auto find = [](const std::vector<std::string>& names, const char* wanted) {
            return std::find(names.begin(), names.end(), wanted) != names.end();
        };
        if (!find(inputs, "pixel_values") || !find(inputs, "input_ids") ||
            !find(outputs, "pred_logits") || !find(outputs, "pred_boxes"))
            return Fail(error, "expected Grounding DINO inputs pixel_values/input_ids and outputs pred_logits/pred_boxes");
        size_t ids_width = 0;
        for (size_t i = 0; i < inputs.size(); ++i) {
            const auto shape = session.InputDims(i);
            if (inputs[i] == "pixel_values") {
                if (shape.size() != 4 || shape[0] > 1 || shape[1] != 3)
                    return Fail(error, "expected Grounding DINO pixel_values [1,3,H,W]");
                input_h = shape[2] > 0 ? static_cast<int>(shape[2]) : 0;
                input_w = shape[3] > 0 ? static_cast<int>(shape[3]) : 0;
                if (shape[2] > 4096 || shape[3] > 4096)
                    return Fail(error, "unreasonable Grounding DINO input size");
            } else if (inputs[i] == "input_ids") {
                if (shape.size() != 2 || shape[0] > 1)
                    return Fail(error, "expected Grounding DINO input_ids [1,L]");
                if (shape[1] > 0) {
                    if (shape[1] < 4 || shape[1] > 512)
                        return Fail(error, "expected a Grounding DINO context of 4 to 512");
                    ids_width = static_cast<size_t>(shape[1]);
                }
            } else if (inputs[i] == "attention_mask") {
                use_mask = true;
                if (shape.size() != 2) return Fail(error, "expected Grounding DINO attention_mask [1,L]");
            } else {
                return Fail(error, "unsupported Grounding DINO input");
            }
        }
        // Output shapes are only knowable after the first run, so the logits
        // width is validated against the tokenized context in Detect.
        context = ids_width ? ids_width : 256;
        width = context;
        if (!input_w) input_w = 800;
        if (!input_h) input_h = 800;
        return true;
    }
};

GroundingDino::GroundingDino() : impl_(std::make_unique<Impl>()) {}
GroundingDino::~GroundingDino() = default;

std::unique_ptr<GroundingDino> GroundingDino::Open(const GroundingModelFiles& files,
        const InferenceOptions& inference, std::string* error) {
    if (error) error->clear();
    std::unique_ptr<GroundingDino> detector(new GroundingDino);
    auto& state = *detector->impl_;
    if (!state.tokenizer.Load(files.vocabulary, error) ||
        !state.session.LoadWithOptions(files.model, inference, error) ||
        !state.Validate(error)) return {};
    return detector;
}

const ProviderReport& GroundingDino::Providers() const { return impl_->session.Providers(); }

std::vector<GroundedObject> GroundingDino::Detect(const RgbaImage& image, std::string_view prompt,
                                                  float threshold, size_t limit, std::string* error) {
    if (error) error->clear();
    auto fail = [&](const char* reason) {
        if (error) *error = reason;
        return std::vector<GroundedObject>{};
    };
    if (!image.Valid()) return fail("expected a valid image");
    if (!(threshold >= 0 && threshold <= 1) || std::isnan(threshold)) return fail("invalid detection threshold");
    if (!limit) return {};

    auto& state = *impl_;
    // Tokenize, then re-wrap with the BERT markers. Phrase token spans shift
    // by one for the leading [CLS].
    std::vector<std::pair<size_t, size_t>> spans;
    auto tokens = state.tokenizer.EncodePhrases(prompt, '.', spans, state.context, error);
    if (tokens.empty()) return {};
    if (spans.empty()) return fail("the prompt contains no phrases");
    const size_t length = tokens.size() + 2;
    std::vector<int64_t> ids(state.context, state.tokenizer.pad_id());
    std::vector<int64_t> mask(state.context, 0);
    ids[0] = state.tokenizer.cls_id();
    std::copy(tokens.begin(), tokens.end(), ids.begin() + 1);
    ids[length - 1] = state.tokenizer.sep_id();
    std::fill_n(mask.begin(), length, 1);

    // ImageNet-normalized NCHW input.
    const RgbaImage resized = ResizeBilinear(image, state.input_w, state.input_h);
    if (!resized.Valid()) return fail("could not resize input image");
    constexpr float mean[3] = {0.485f, 0.456f, 0.406f};
    constexpr float stddev[3] = {0.229f, 0.224f, 0.225f};
    const size_t plane = static_cast<size_t>(state.input_w) * state.input_h;
    std::vector<float> pixels(3 * plane);
    for (int c = 0; c < 3; ++c) {
        for (size_t i = 0; i < plane; ++i)
            pixels[c * plane + i] = (resized.pixels[4 * i + c] / 255.f - mean[c]) / stddev[c];
    }

    std::vector<AI::Onnx::Input> inputs{
        {"pixel_values", {1, 3, state.input_h, state.input_w}, pixels.data()},
        {"input_ids", {1, static_cast<int64_t>(state.context)}, nullptr, ids.data()}};
    if (state.use_mask)
        inputs.push_back({"attention_mask", {1, static_cast<int64_t>(state.context)}, nullptr, mask.data()});
    // One inference for both heads: TensorView borrows session memory only
    // until the next Run, so back-to-back RunOutput calls would corrupt the
    // first view — Run returns every output in a single pass instead.
    std::vector<AI::Onnx::TensorView> outputs;
    if (!state.session.Run(inputs, &outputs, error)) return {};
    AI::Onnx::TensorView logits, boxes;
    for (const auto& out : outputs) {
        if (out.name == "pred_logits") logits = out;
        else if (out.name == "pred_boxes") boxes = out;
    }
    if (!logits.data || logits.dims.size() != 3 || logits.dims[0] != 1 ||
        static_cast<size_t>(logits.dims[2]) != state.width ||
        !boxes.data || boxes.dims.size() != 3 || boxes.dims[2] != 4 ||
        boxes.dims[1] != logits.dims[1])
        return fail("unexpected Grounding DINO output shapes");
    const auto queries = static_cast<size_t>(logits.dims[1]);

    // Phrase texts in order, for labels. Split at '.' and trim whitespace.
    std::vector<std::string> names;
    for (size_t start = 0; start <= prompt.size();) {
        const auto end = prompt.find('.', start);
        auto part = prompt.substr(start, end == std::string_view::npos ? end : end - start);
        while (!part.empty() && static_cast<unsigned char>(part.front()) <= ' ') part.remove_prefix(1);
        while (!part.empty() && static_cast<unsigned char>(part.back()) <= ' ') part.remove_suffix(1);
        if (!part.empty()) names.emplace_back(part);
        if (end == std::string_view::npos) break;
        start = end + 1;
    }

    std::vector<GroundedObject> result;
    for (size_t q = 0; q < queries; ++q) {
        const float* row = logits.data + q * state.width;
        float best_score = 0;
        size_t best_phrase = spans.size();
        for (size_t p = 0; p < spans.size(); ++p) {
            float score = 0;
            // Token index i sits at input position i+1 behind the leading
            // [CLS]; the logits row shares that indexing.
            for (size_t pos = spans[p].first + 1; pos <= spans[p].second && pos < state.width; ++pos)
                score = std::max(score, Sigmoid(row[pos]));
            if (score > best_score) {
                best_score = score;
                best_phrase = p;
            }
        }
        if (best_phrase == spans.size() || best_score < threshold) continue;
        const float* box = boxes.data + q * 4;
        const float cx = box[0] * image.width, cy = box[1] * image.height;
        const float hw = box[2] * image.width / 2, hh = box[3] * image.height / 2;
        GroundedObject object;
        object.score = best_score;
        object.x0 = std::clamp(cx - hw, 0.f, static_cast<float>(image.width));
        object.y0 = std::clamp(cy - hh, 0.f, static_cast<float>(image.height));
        object.x1 = std::clamp(cx + hw, 0.f, static_cast<float>(image.width));
        object.y1 = std::clamp(cy + hh, 0.f, static_cast<float>(image.height));
        object.phrase = best_phrase < names.size() ? names[best_phrase] : std::string();
        result.push_back(std::move(object));
    }
    std::sort(result.begin(), result.end(), [](const GroundedObject& a, const GroundedObject& b) {
        return a.score > b.score;
    });
    if (result.size() > limit) result.resize(limit);
    return result;
}

}  // namespace XER::MVE
