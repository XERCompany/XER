#include "mve_clip.h"

#include "mve_clip_tokenizer.h"
#include "mve_image_model.h"
#include "mve_sentencepiece.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <unordered_map>
#include <utility>

namespace XER::MVE {
namespace {

bool Fail(std::string* error, const char* reason) {
    if (error) *error = reason;
    return false;
}

struct Gallery {
    std::vector<std::string> names;
    std::vector<std::vector<float>> vectors;
    std::unordered_map<std::string, size_t> offsets;

    void Put(const std::string& name, std::vector<float> vector) {
        const auto [it, inserted] = offsets.emplace(name, names.size());
        if (!inserted) {
            vectors[it->second] = std::move(vector);
            return;
        }
        names.push_back(name);
        vectors.push_back(std::move(vector));
    }

    bool Remove(const std::string& name) {
        const auto found = offsets.find(name);
        if (found == offsets.end()) return false;
        const size_t pos = found->second;
        if (pos != names.size() - 1) {
            names[pos] = std::move(names.back());
            vectors[pos] = std::move(vectors.back());
            offsets.at(names[pos]) = pos;
        }
        names.pop_back();
        vectors.pop_back();
        offsets.erase(found);
        return true;
    }

    std::vector<ClipMatch> Rank(std::span<const float> query, size_t limit) const {
        std::vector<ClipMatch> result;
        for (const auto& match : SearchImages(query, vectors, limit))
            result.push_back({names[match.index], match.similarity});
        return result;
    }
};

}  // namespace

struct ClipSearch::Impl {
    ImageModel vision;
    AI::Onnx::Session text;
    detail::ClipTokenizer tokenizer;
    detail::SentencePieceTokenizer sp_tokenizer;
    Gallery images, labels;
    size_t context = 77;
    size_t batch_limit = 8;
    size_t dimension = 0;
    bool use_mask = false;
    // Multilingual text encoders (XLM-Roberta family) tokenize with
    // SentencePiece, keep letter case, pad with <pad> and allow longer
    // contexts than the English byte-level CLIP vocabulary.
    bool multilingual = false;

    size_t ContextCap() const { return multilingual ? 512 : 77; }

    std::vector<int64_t> Tokenize(std::string_view prompt, std::string* error) {
        return multilingual ? sp_tokenizer.Encode(prompt, context, error)
                            : tokenizer.Encode(prompt, context, error);
    }

    bool CheckTextModel(std::string* error) {
        const auto& names = text.InputNames();
        const auto& outputs = text.OutputNames();
        if (names.empty() || names.size() > 2 ||
            std::find(names.begin(), names.end(), "input_ids") == names.end() ||
            std::find(outputs.begin(), outputs.end(), "text_embeds") == outputs.end())
            return Fail(error, "expected a CLIP text encoder with input_ids and text_embeds");
        const auto cap = static_cast<int64_t>(ContextCap());
        size_t fixed = 0;
        for (size_t i = 0; i < names.size(); ++i) {
            if (names[i] == "attention_mask") use_mask = true;
            else if (names[i] != "input_ids") return Fail(error, "unsupported CLIP text input");
            const auto shape = text.InputDims(i);
            if (shape.size() != 2 || shape[0] > 1 || shape[1] > cap ||
                (shape[1] > 0 && (shape[1] < 3 || (fixed && fixed != static_cast<size_t>(shape[1])))))
                return Fail(error, multilingual
                    ? "expected CLIP text inputs [batch,context] with 3 to 512 positions"
                    : "expected CLIP text inputs [batch,context] with 3 to 77 positions");
            if (shape[0] == 1) batch_limit = 1;
            if (shape[1] > 0) fixed = static_cast<size_t>(shape[1]);
        }
        if (fixed) context = fixed;
        return true;
    }

    bool CheckDimension(size_t size, std::string* error) {
        if (!size || size > 8192 || (dimension && size != dimension))
            return Fail(error, "incompatible CLIP embedding dimensions");
        dimension = size;
        return true;
    }

    // Tokenize a small batch. Only the first end marker belongs to the
    // prompt. Padding repeats the end ID for English CLIP or uses the
    // SentencePiece <pad> token, with attention zero where supported.
    std::vector<std::vector<float>> Encode(std::span<const std::string_view> prompts, std::string* error) {
        const auto batch = static_cast<int64_t>(prompts.size());
        std::vector<int64_t> ids, mask;
        ids.reserve(prompts.size() * context);
        if (use_mask) mask.reserve(prompts.size() * context);
        for (const auto prompt : prompts) {
            auto tokens = Tokenize(prompt, error);
            if (tokens.empty()) return {};
            const int64_t padding = multilingual ? sp_tokenizer.pad_id() : tokens.back();
            ids.insert(ids.end(), tokens.begin(), tokens.end());
            ids.insert(ids.end(), context - tokens.size(), padding);
            if (use_mask) {
                mask.insert(mask.end(), tokens.size(), 1);
                mask.insert(mask.end(), context - tokens.size(), 0);
            }
        }
        const std::vector<int64_t> dims{batch, static_cast<int64_t>(context)};
        std::vector<AI::Onnx::Input> inputs{{"input_ids", dims, nullptr, ids.data()}};
        if (use_mask) inputs.push_back({"attention_mask", dims, nullptr, mask.data()});
        AI::Onnx::TensorView output;
        if (!text.RunOutput(inputs, "text_embeds", &output, error)) return {};
        if (!output.data || output.dims.size() != 2 || output.dims[0] != batch ||
            output.dims[1] < 1 || output.dims[1] > 8192) {
            Fail(error, "expected CLIP text embeddings [batch,D]");
            return {};
        }
        const auto width = static_cast<size_t>(output.dims[1]);
        std::vector<std::vector<float>> result;
        result.reserve(prompts.size());
        for (size_t i = 0; i < prompts.size(); ++i) {
            const float* row = output.data + i * width;
            double squared = 0;
            for (size_t j = 0; j < width; ++j) squared += static_cast<double>(row[j]) * row[j];
            if (!std::isfinite(squared) || squared <= 0) {
                Fail(error, "invalid CLIP text embedding");
                return {};
            }
            auto& normalized = result.emplace_back(row, row + width);
            const double norm = std::sqrt(squared);
            for (auto& value : normalized) value = static_cast<float>(value / norm);
        }
        if (!CheckDimension(width, error)) return {};
        return result;
    }
};

ClipSearch::ClipSearch() : impl_(std::make_unique<Impl>()) {}
ClipSearch::~ClipSearch() = default;

std::unique_ptr<ClipSearch> ClipSearch::Open(const ClipModelFiles& files,
        const InferenceOptions& inference, std::string* error) {
    if (error) error->clear();
    std::unique_ptr<ClipSearch> search(new ClipSearch);
    auto& state = *search->impl_;
    ImageModelOptions options;
    options.mean = {0.48145466f, 0.4578275f, 0.40821073f};
    options.stddev = {0.26862954f, 0.26130258f, 0.27577711f};
    options.output = "image_embeds";
    options.dynamic_width = options.dynamic_height = 224;
    options.center_crop = true;
    // The vocabulary format selects the tokenizer family: JSON is the
    // English byte-level BPE vocabulary, anything else is probed as a
    // binary SentencePiece model for multilingual text encoders.
    bool multilingual = false;
    {
        std::ifstream probe(files.vocabulary, std::ios::binary);
        char first = 0;
        while (probe.get(first) && (first == ' ' || first == '\t' || first == '\r' || first == '\n')) first = 0;
        multilingual = first != '{';
    }
    state.multilingual = multilingual;
    const bool tokenized = multilingual
        ? state.sp_tokenizer.Load(files.vocabulary, error)
        : state.tokenizer.Load(files.vocabulary, files.merges, error);
    if (!tokenized ||
        !state.vision.Load(files.vision, inference, options, error) ||
        !state.text.LoadWithOptions(files.text, inference, error) || !state.CheckTextModel(error)) return {};
    return search;
}

const ProviderReport& ClipSearch::VisionProvider() const { return impl_->vision.Providers(); }
const ProviderReport& ClipSearch::TextProvider() const { return impl_->text.Providers(); }

std::vector<float> ClipSearch::EmbedImage(const RgbaImage& image, std::string* error) {
    auto vector = impl_->vision.Embed(image, error);
    if (vector.empty() || !impl_->CheckDimension(vector.size(), error)) return {};
    return vector;
}

std::vector<float> ClipSearch::EmbedText(std::string_view prompt, std::string* error) {
    auto rows = impl_->Encode({&prompt, 1}, error);
    if (rows.empty()) return {};
    return std::move(rows.front());
}

std::vector<std::vector<float>> ClipSearch::EmbedImages(std::span<const RgbaImage> images,
                                                        size_t batch_size, std::string* error) {
    auto rows = impl_->vision.EmbedBatch(images, batch_size, error);
    if (!rows.empty() && !impl_->CheckDimension(rows.front().size(), error)) return {};
    return rows;
}

bool ClipSearch::IndexImage(const std::string& id, const RgbaImage& image, std::string* error) {
    if (id.empty() || id.size() > 4096) return Fail(error, "expected an image ID of 1 to 4096 bytes");
    auto vector = EmbedImage(image, error);
    if (vector.empty()) return false;
    impl_->images.Put(id, std::move(vector));
    return true;
}

bool ClipSearch::RemoveImage(const std::string& id) { return impl_->images.Remove(id); }
void ClipSearch::ClearImages() { impl_->images = {}; }
size_t ClipSearch::ImageCount() const { return impl_->images.names.size(); }

std::vector<ClipMatch> ClipSearch::SearchText(std::string_view prompt, size_t limit, std::string* error) {
    if (error) error->clear();
    if (!limit || !ImageCount()) return {};
    return impl_->images.Rank(EmbedText(prompt, error), limit);
}

std::vector<ClipMatch> ClipSearch::SearchImage(const RgbaImage& image, size_t limit, std::string* error) {
    if (error) error->clear();
    if (!limit || !ImageCount()) return {};
    return impl_->images.Rank(EmbedImage(image, error), limit);
}

std::vector<ClipMatch> ClipSearch::SearchIndexed(const std::string& id, size_t limit, std::string* error) const {
    if (error) error->clear();
    const auto& gallery = impl_->images;
    const auto it = gallery.offsets.find(id);
    if (it == gallery.offsets.end()) {
        Fail(error, "unknown image ID");
        return {};
    }
    if (!limit || ImageCount() < 2) return {};
    // Identical photos can tie with the query. Exclude only the requested ID.
    auto hits = gallery.Rank(gallery.vectors[it->second], std::min(limit, ImageCount() - 1) + 1);
    std::erase_if(hits, [&](const ClipMatch& match) { return match.name == id; });
    if (hits.size() > limit) hits.pop_back();
    return hits;
}

bool ClipSearch::SetLabels(std::span<const std::string> prompts, std::string* error) {
    if (error) error->clear();
    if (prompts.size() > 1024) return Fail(error, "too many CLIP labels");
    Gallery prepared;
    for (size_t start = 0; start < prompts.size(); start += impl_->batch_limit) {
        const auto batch = prompts.subspan(start, std::min(impl_->batch_limit, prompts.size() - start));
        std::vector<std::string_view> views(batch.begin(), batch.end());
        auto rows = impl_->Encode(views, error);
        if (rows.empty()) return false;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (prepared.offsets.contains(batch[i])) return Fail(error, "duplicate CLIP label");
            prepared.Put(batch[i], std::move(rows[i]));
        }
    }
    impl_->labels = std::move(prepared);
    return true;
}

std::vector<ClipMatch> ClipSearch::Classify(const RgbaImage& image, size_t limit, std::string* error) {
    if (error) error->clear();
    if (!limit || impl_->labels.names.empty()) return {};
    return impl_->labels.Rank(EmbedImage(image, error), limit);
}

std::vector<ClipMatch> ClipSearch::ClassifyIndexed(const std::string& id, size_t limit, std::string* error) const {
    if (error) error->clear();
    const auto& gallery = impl_->images;
    const auto it = gallery.offsets.find(id);
    if (it == gallery.offsets.end()) {
        Fail(error, "unknown image ID");
        return {};
    }
    return impl_->labels.Rank(gallery.vectors[it->second], limit);
}

}  // namespace XER::MVE
