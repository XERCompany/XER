#pragma once

// Shared checkerboard-composite helper for color-editing widgets
// (color_picker, gradient_editor). Extracted from identical copies:
// composites a srgb color over a 4px checkerboard background into a BGRA
// pixel, used for alpha-preview swatches.

#include <cstdint>

#include "theme/tokens.h"
#include "ui/colorspace/oklch.h"

namespace XER::UI::Widgets {

inline void CheckerBgra(Theme::Color color, int x, int y, std::uint8_t* px) {
    const bool dark = ((x / 4) + (y / 4)) % 2 == 0;
    const float bg = dark ? 0.42f : 0.72f;
    color = XER::UI::ColorSpace::ClampSrgb(color);
    const float a = color.a;
    px[0] = static_cast<std::uint8_t>((color.b * a + bg * (1.0f - a)) * 255.0f + 0.5f);
    px[1] = static_cast<std::uint8_t>((color.g * a + bg * (1.0f - a)) * 255.0f + 0.5f);
    px[2] = static_cast<std::uint8_t>((color.r * a + bg * (1.0f - a)) * 255.0f + 0.5f);
    px[3] = 255;
}

}  // namespace XER::UI::Widgets
