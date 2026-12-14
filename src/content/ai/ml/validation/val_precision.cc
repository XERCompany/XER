#include "val_precision.h"
#include <algorithm>
#include <set>
#include "content/ai/ml/validation/val_metric_averaging.h"

namespace XER::ML::Validation {

float ValPrecision::Compute(const std::vector<int>& predictions,
                             const std::vector<int>& ground_truth,
                             int positive_class) {
    int tp = 0, fp = 0;
    for (size_t i = 0; i < predictions.size() && i < ground_truth.size(); ++i) {
        if (predictions[i] == positive_class) {
            if (ground_truth[i] == positive_class) ++tp;
            else ++fp;
        }
    }
    return (tp + fp > 0) ? static_cast<float>(tp) / static_cast<float>(tp + fp) : 0.0f;
}

float ValPrecision::MacroAverage(const std::vector<int>& predictions,
                                  const std::vector<int>& ground_truth) {
    return XER::AI::ML::Validation::MacroAverageClasses(
        predictions, ground_truth,
        [](const std::vector<int>& p, const std::vector<int>& g, int c) {
            return Compute(p, g, c);
        });
}

}  // namespace XER::ML::Validation
