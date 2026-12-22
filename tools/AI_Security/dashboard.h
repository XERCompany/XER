#pragma once

#include "content/mve/mve_cctv.h"
#include "ui/rendering/renderer.h"
#include "ui/theme/theme.h"

#include <array>

namespace XER::Security {

enum Control { Source, Detector, Filter, Provider, Start, ThemeMode, Count };
using Controls = std::array<UI::Layout::Rect, Count>;

struct MonitorView {
    UI::Theme::Provider theme;
    std::string source = "Default camera";
    std::string detector = "Off", filter = "Off", provider = "Auto";
    std::string message;
    MVE::CctvSnapshot stats;
    bool running = false, stopping = false;
    int hover = -1, focus = -1;
    std::vector<uint8_t> bgra;
    bool Enabled(int i) const {
        return i == ThemeMode || (!stopping && (!running || i == Start));
    }
};

Controls LayoutControls(float width, float height);
void Paint(UI::Rendering::Renderer& canvas, const MonitorView& view, float width, float height);

}  // namespace XER::Security
