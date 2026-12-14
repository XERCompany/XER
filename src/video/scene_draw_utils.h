#pragma once

// Shared tiny software-drawing toolkit for the demo/video scene renderers
// (music_bass_eq_clip, rotating_cube_scene). Extracted from copy-pasted
// anonymous-namespace copies: the RgbColor struct, color mixing and pixel
// placement helpers.

#include <algorithm>
#include <cstdint>

namespace video {

struct RgbColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
};

inline float Clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

inline RgbColor MixColors(RgbColor a, RgbColor b, float amount) {
    amount = Clamp01(amount);
    const float inverse = 1.0f - amount;
    return RgbColor{
        static_cast<uint8_t>(std::clamp(a.r * inverse + b.r * amount, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(a.g * inverse + b.g * amount, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(a.b * inverse + b.b * amount, 0.0f, 255.0f)),
    };
}

}  // namespace video
