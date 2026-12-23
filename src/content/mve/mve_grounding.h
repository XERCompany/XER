#pragma once

// Open-set object detection through Grounding DINO ONNX exports.
//
// Unlike the fixed-class ObjectDetector, the detector is conditioned on a
// free-text caption: the model scores every query box against every text
// token, so phrases like "red car" or "a dog. a person" become detection
// classes at query time. The text tower is a BERT-family encoder tokenized
// with WordPiece (mve_wordpiece.h).
//
// Model contract (HuggingFace GroundingDinoForObjectDetection style):
//   inputs:  pixel_values [1,3,H,W] float32, ImageNet normalization
//            input_ids [1,L] int64, optional attention_mask [1,L] int64
//   outputs: pred_logits [1,Q,L] float — raw per-token logits (sigmoid applied
//            here, not in the graph), pred_boxes [1,Q,4] cxcywh normalized
// Post-processing: a box passes when the maximum sigmoid logit across one
// phrase's token span exceeds the threshold. Phrases split at '.', matching
// the Grounding DINO caption convention.

#include "mve_image.h"
#include "mve_inference.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace XER::MVE {

struct GroundingModelFiles {
    std::string model;       // fused vision+text ONNX export
    std::string vocabulary;  // BERT vocab.txt for the WordPiece tokenizer
};

struct GroundedObject {
    std::string phrase;  // prompt phrase text that accepted this box
    float score = 0;     // maximum sigmoid logit across the phrase tokens
    float x0 = 0;        // image coordinates
    float y0 = 0;
    float x1 = 0;
    float y1 = 0;
};

class GroundingDino {
public:
    static std::unique_ptr<GroundingDino> Open(const GroundingModelFiles& files,
        const InferenceOptions& inference = {}, std::string* error = nullptr);
    ~GroundingDino();

    const ProviderReport& Providers() const;

    // Detect prompt phrases in one image. Boxes are sorted by score and
    // limited. An empty vector with a cleared error means no phrase scored
    // above the threshold.
    std::vector<GroundedObject> Detect(const RgbaImage& image, std::string_view prompt,
                                       float threshold = 0.25f, size_t limit = 100,
                                       std::string* error = nullptr);

private:
    GroundingDino();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::MVE
