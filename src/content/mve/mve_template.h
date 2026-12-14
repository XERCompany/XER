#pragma once

// Template matching for MVE object detection — the classical path when no
// neural detector is loaded. Normalized cross-correlation (NCC) computed
// with integral images: sum over template window in O(1), so the full
// search is O(W*H) independent of template size. Multi-scale search scales
// the template over a pyramid range.

#include "mve_image.h"

#include <vector>

namespace XER::MVE {

struct TemplateMatch {
    int x = 0;
    int y = 0;
    int width = 0;   // matched template size (after scaling)
    int height = 0;
    float score = 0.0f;  // NCC in [-1, 1]; values above ~0.7 are solid matches
};

// Best match of `tmpl` inside `src` at native scale. Returns score -2 when
// the template is degenerate (zero variance) or larger than the image.
TemplateMatch MatchTemplate(const GrayImage& src, const GrayImage& tmpl);

// Multi-scale search: template scaled over [min_scale, max_scale] in steps
// of ~sqrt(2)/2 octave spacing; returns matches above min_score, NMSed.
std::vector<TemplateMatch> MatchTemplateMultiScale(const GrayImage& src, const GrayImage& tmpl,
                                                   float min_scale = 0.5f, float max_scale = 2.0f,
                                                   float min_score = 0.7f, int max_matches = 8);

}  // namespace XER::MVE
