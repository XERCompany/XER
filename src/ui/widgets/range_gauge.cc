#include "range_gauge.h"
#include "style/style_values.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

RangeGauge::RangeGauge() = default;

std::shared_ptr<RangeGauge> RangeGauge::Create() {
    return std::shared_ptr<RangeGauge>(new RangeGauge());
}

void RangeGauge::SetRange(float min, float max) {
    min_ = min;
    max_ = max > min ? max : min + 1.0f;
    Invalidate();
}

void RangeGauge::SetValue(float value) {
    value_ = value;
    Invalidate();
}

void RangeGauge::SetZones(std::vector<Zone> zones) {
    zones_ = std::move(zones);
    Invalidate();
}

void RangeGauge::SetCaption(std::string caption) {
    caption_ = std::move(caption);
    Invalidate();
}

void RangeGauge::SetUnit(std::string unit) {
    unit_ = std::move(unit);
    Invalidate();
}

void RangeGauge::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size RangeGauge::GetMinSize() const { return {120.0f, caption_.empty() ? 30.0f : 46.0f}; }
Layout::Size RangeGauge::GetPreferredSize() const { return {240.0f, caption_.empty() ? 34.0f : 52.0f}; }
Layout::Size RangeGauge::GetMaxSize() const { return {100000.0f, 72.0f}; }

void RangeGauge::Tick(double) {}

bool RangeGauge::HandleEvent(const Event&) {
    return false;
}

void RangeGauge::Render(Rendering::Renderer& renderer,
                        const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    const float caption_h = caption_.empty() ? 0.0f : 16.0f;
    float y = b.y;
    if (!caption_.empty()) {
        Rendering::TextStyle cap_style;
        cap_style.size = 10.0f;
        cap_style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &cap_style);
        renderer.DrawText(caption_, {b.x, y, b.width, 14.0f}, cap_style);
        y += caption_h;
    }

    // Track band with zones painted behind.
    const float track_h = 10.0f;
    const Layout::Rect track{b.x, y + 4.0f, b.width, track_h};
    renderer.FillRect(track, tokens.input, track_h * 0.5f);

    auto x_of = [&](float v) {
        return track.x + std::clamp((v - min_) / (max_ - min_), 0.0f, 1.0f) * track.width;
    };

    renderer.PushClip(track);
    for (const auto& z : zones_) {
        Theme::Color zc{z.r, z.g, z.b, 0.45f};
        const float x0 = x_of(z.from);
        const float x1 = x_of(z.to);
        if (x1 > x0) {
            renderer.FillRect({x0, track.y, x1 - x0, track.height}, zc, 0.0f);
        }
    }
    renderer.PopClip();
    renderer.StrokeRect(track, tokens.border, 1.0f, track_h * 0.5f);

    // Value marker: a needle through the band with a small flag — the
    // "you are here" reading.
    const float vx = x_of(value_);
    renderer.DrawLine({vx, track.y - 3.0f}, {vx, track.y + track.height + 3.0f},
                      tokens.foreground, 2.0f);

    // Value label right-aligned at the end of the scale line.
    if (!unit_.empty() || true) {
        char num[32];
        std::snprintf(num, sizeof(num), "%.1f%s", static_cast<double>(value_), unit_.c_str());
        Rendering::TextStyle val_style;
        val_style.size = 10.0f;
        val_style.weight = 600;
        val_style.color = tokens.foreground;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &val_style);
        const auto measured = renderer.MeasureText(num, val_style);
        renderer.DrawText(num, {b.x + b.width - measured.width,
                                track.y + track.height + 4.0f,
                                measured.width + 1.0f, measured.height + 1.0f}, val_style);
    }

    // Min/max scale labels.
    Rendering::TextStyle scale_style;
    scale_style.size = 9.0f;
    scale_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &scale_style);
    char minbuf[24], maxbuf[24];
    std::snprintf(minbuf, sizeof(minbuf), "%g", static_cast<double>(min_));
    std::snprintf(maxbuf, sizeof(maxbuf), "%g", static_cast<double>(max_));
    const float label_y = track.y + track.height + 4.0f;
    renderer.DrawText(minbuf, {b.x, label_y, 60.0f, 12.0f}, scale_style);
    const auto maxmeasured = renderer.MeasureText(maxbuf, scale_style);
    // Max label shifts left to avoid colliding with the value label.
    renderer.DrawText(maxbuf, {b.x + b.width - maxmeasured.width - 64.0f,
                               label_y, maxmeasured.width + 1.0f, 12.0f}, scale_style);
}

} // namespace XER::UI::Widgets
