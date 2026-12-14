#include "val_recall.h"
#include <set>
#include "content/ai/ml/validation/val_metric_averaging.h"

namespace XER::ML::Validation {

float ValRecall::Compute(const std::vector<int>& predictions,
                          const std::vector<int>& ground_truth,
                          int positive_class) {
    int tp = 0, fn = 0;
    for (size_t i = 0; i < predictions.size() && i < ground_truth.size(); ++i) {
        if (ground_truth[i] == positive_class) {
            if (predictions[i] == positive_class) ++tp;
            else ++fn;
        }
    }
    return (tp + fn > 0) ? static_cast<float>(tp) / static_cast<float>(tp + fn) : 0.0f;
}

float ValRecall::MacroAverage(const std::vector<int>& predictions,
                               const std::vector<int>& ground_truth) {
    return XER::AI::ML::Validation::MacroAverageClasses(
        predictions, ground_truth,
        [](const std::vector<int>& p, const std::vector<int>& g, int c) {
            return Compute(p, g, c);
        });
}

}  // namespace XER::ML::Validation
