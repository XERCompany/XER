#pragma once

#include "layout/geometry.h"

#include <cmath>

namespace XER::UI::Rendering {

struct ImagePlacement {
    Layout::Rect source;
    Layout::Rect destination;
};

// Source units are chosen by the backend (pixels for software, DIPs for
// Direct2D). Destination and all overlay geometry use layout coordinates.
inline ImagePlacement FitImage(Layout::Size size, Layout::Rect box, int fit) {
    if (!(size.width > 0 && size.height > 0 && box.width > 0 && box.height > 0) ||
        !std::isfinite(size.width) || !std::isfinite(size.height) ||
        !std::isfinite(box.width) || !std::isfinite(box.height)) return {};
    Layout::Rect src{0, 0, size.width, size.height};
    if (fit == 1) {  // cover
        const float scale = std::max(box.width / size.width, box.height / size.height);
        src.width = box.width / scale;
        src.height = box.height / scale;
        src.x = (size.width - src.width) * 0.5f;
        src.y = (size.height - src.height) * 0.5f;
    } else if (fit == 2) {  // contain
        const float scale = std::min(box.width / size.width, box.height / size.height);
        box.x += (box.width - scale * size.width) * 0.5f;
        box.y += (box.height - scale * size.height) * 0.5f;
        box.width = size.width * scale;
        box.height = size.height * scale;
    }
    return {src, box};
}

}  // namespace XER::UI::Rendering
