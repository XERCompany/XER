#pragma once

#include <string>
#include <vector>

namespace XER::Games::OfficeEngineer2027 {

struct FeatureSupport {
    std::string name;
    bool available = false;
    std::string detail;
};

std::vector<FeatureSupport> DetectEngineFeatures();
std::string FormatEngineFeatures(const std::vector<FeatureSupport>& features);
bool HasXbyakSupport();

}  // namespace XER::Games::OfficeEngineer2027
