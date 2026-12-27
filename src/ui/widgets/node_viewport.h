#pragma once

namespace XER::UI::Widgets::NodeViewport {
inline bool Visible(double x, double y, double w, double h, double width, double height) {
    constexpr double padding = 60;
    return x + w >= -padding && x <= width + padding &&
           y + h >= -padding && y <= height + padding;
}
inline bool Contains(double x, double y, double w, double h, double px, double py) {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}
}
