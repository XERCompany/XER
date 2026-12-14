#pragma once

// Shared class-averaging helpers for per-class validation metrics
// (precision/recall/F1). Extracted from identical copies in val_precision.cc,
// val_recall.cc and val_f1score.cc: iterate the label set of the ground truth
// and average the per-class metric the caller computes.

#include <vector>
#include <set>

namespace XER::AI::ML::Validation {

template <typename ComputeFn>
inline float MacroAverageClasses(const std::vector<int>& predictions,
                                 const std::vector<int>& ground_truth,
                                 ComputeFn compute) {
    std::set<int> classes(ground_truth.begin(), ground_truth.end());
    if (classes.empty()) return 0.0f;
    float sum = 0.0f;
    for (int c : classes) sum += compute(predictions, ground_truth, c);
    return sum / static_cast<float>(classes.size());
}

}  // namespace XER::AI::ML::Validation
