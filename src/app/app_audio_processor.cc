#include "app/app_audio_processor.h"

#include <algorithm>
#include <cmath>

namespace XER::App {

AudioProcessor::AudioProcessor()
    : initialized_(false) {
}

AudioProcessor::~AudioProcessor() {
}

bool AudioProcessor::Initialize() {
    // Initialize audio processing system
    initialized_ = true;
    return true;
}

bool AudioProcessor::ApplyEffectLive(const std::string& effect_name, float param1, float param2) {
    if (!initialized_ || !std::isfinite(param1) || !std::isfinite(param2)) return false;
    const auto effects = GetAvailableEffects();
    return std::find(effects.begin(), effects.end(), effect_name) != effects.end();
}

bool AudioProcessor::ApplyPreset(const std::string& preset_name) {
    if (!initialized_) return false;
    const auto presets = GetAvailablePresets();
    return std::find(presets.begin(), presets.end(), preset_name) != presets.end();
}

std::vector<std::string> AudioProcessor::GetAvailableEffects() const {
    if (!initialized_) return {};
    
    // Return list of available effects
    return {
        "reverb",
        "delay",
        "chorus",
        "flanger",
        "phaser",
        "distortion",
        "compressor",
        "eq"
    };
}

std::vector<std::string> AudioProcessor::GetAvailablePresets() const {
    if (!initialized_) return {};
    
    // Return list of available presets
    return {
        "clean",
        "bright",
        "warm",
        "crunch",
        "metal",
        "ambient"
    };
}

}  // namespace XER::App