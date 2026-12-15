#include "widgets/segmented_meter.h"

#include <algorithm>
#include <cstdio>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kTrackHeight = 10.0f;
constexpr float kLegendRowHeight = 18.0f;
constexpr float kLegendGap = 8.0f;
constexpr float kDotSize = 8.0f;
// Auto palette: distinct hues spread evenly, moderate saturation.
constexpr float kPalette[][3] = {
    {0.35f, 0.6f, 0.95f}, {0.9f, 0.55f, 0.25f}, {0.35f, 0.75f, 0.45f},
    {0.85f, 0.35f, 0.4f},  {0.65f, 0.45f, 0.85f}, {0.9f, 0.8f, 0.3f},
};
constexpr int kPaletteCount = 6;
} // namespace

SegmentedMeter::SegmentedMeter() = default;

std::shared_ptr<SegmentedMeter> SegmentedMeter::Create() {
    return std::shared_ptr<SegmentedMeter>(new SegmentedMeter());
}

void SegmentedMeter::SetSegments(std::vector<Segment> segments) {
    segments_ = std::move(segments);
    Invalidate();
}

void SegmentedMeter::SetTotal(float total) {
    total_ = total;
    Invalidate();
}

void SegmentedMeter::SetShowLegend(bool show) {
    show_legend_ = show;
    Invalidate();
}

void SegmentedMeter::SetUnit(std::string unit) {
    unit_ = std::move(unit);
    Invalidate();
}

void SegmentedMeter::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

void SegmentedMeter::Tick(double dt_seconds) {
    if (anim_ < 1.0f) {
        anim_ = std::min(1.0f, anim_ + static_cast<float>(dt_seconds) * 2.2f);
        Invalidate();
    }
}

bool SegmentedMeter::HandleEvent(const Event&) {
    return false;
}

void SegmentedMeter::Render(Rendering::Renderer& renderer,
                            const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || segments_.empty()) return;

    float sum = 0.0f;
    for (const auto& s : segments_) sum += std::max(0.0f, s.value);
    const float total = total_ > 0.0f ? total_ : sum;
    if (total <= 0.0f) return;

    // Track: rounded container, segments left to right, remainder as
    // the bare track fill.
    const Layout::Rect track{b.x, b.y + 4.0f, b.width, kTrackHeight};
    renderer.FillRect(track, tokens.secondary, kTrackHeight * 0.5f);

    float x = b.x;
    int auto_index = 0;
    const float anim_scale = 0.15f + 0.85f * anim_;
    renderer.PushClip(track);
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        const auto& s = segments_[i];
        if (s.value <= 0.0f) continue;
        Theme::Color color;
        if (s.r >= 0.0f) {
            color = {s.r, s.g, s.b, 1.0f};
        } else {
            const auto& p = kPalette[auto_index % kPaletteCount];
            color = {p[0], p[1], p[2], 1.0f};
        }
        ++auto_index;
        const float frac = s.value / total;
        const float w = b.width * frac * anim_scale;
        renderer.FillRect({x, track.y, w, kTrackHeight}, color, 0.0f);
        x += w;
    }
    renderer.PopClip();

    if (!show_legend_) return;

    // Legend: wrapping rows of dot + label + value.
    float lx = b.x;
    float ly = track.Bottom() + kLegendGap;
    Rendering::TextStyle label_style;
    label_style.size = 11.0f;
    label_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &label_style);
    Rendering::TextStyle value_style;
    value_style.size = 11.0f;
    value_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &value_style);

    auto_index = 0;
    for (const auto& s : segments_) {
        if (s.value <= 0.0f) continue;
        Theme::Color color;
        if (s.r >= 0.0f) {
            color = {s.r, s.g, s.b, 1.0f};
        } else {
            const auto& p = kPalette[auto_index % kPaletteCount];
            color = {p[0], p[1], p[2], 1.0f};
        }
        ++auto_index;

        char buf[48];
        std::snprintf(buf, sizeof(buf), "%.4g%s",
                      static_cast<double>(s.value), unit_.c_str());
        const float label_w =
            renderer.MeasureText(s.label, label_style).width;
        const float value_w =
            renderer.MeasureText(buf, value_style).width;
        const float item_w = kDotSize + 6.0f + label_w + 8.0f + value_w + 14.0f;
        if (lx + item_w > b.x + b.width && lx > b.x) {
            lx = b.x;
            ly += kLegendRowHeight;
        }
        if (ly + kLegendRowHeight > b.Bottom()) break;

        renderer.FillRect({lx, ly + 5.0f, kDotSize, kDotSize}, color,
                          kDotSize * 0.5f);
        renderer.DrawText(s.label,
                          {lx + kDotSize + 6.0f, ly, label_w + 1.0f,
                           kLegendRowHeight},
                          label_style);
        renderer.DrawText(buf,
                          {lx + kDotSize + 6.0f + label_w + 8.0f, ly,
                           value_w + 1.0f, kLegendRowHeight},
                          value_style);
        lx += item_w;
    }
}

Layout::Size SegmentedMeter::GetMinSize() const { return {120.0f, 20.0f}; }

Layout::Size SegmentedMeter::GetPreferredSize() const {
    const float legend_h = show_legend_ ? 2.0f * kLegendRowHeight + kLegendGap
                                        : 0.0f;
    return {300.0f, 4.0f + kTrackHeight + legend_h};
}

Layout::Size SegmentedMeter::GetMaxSize() const {
    return {100000.0f, 120.0f};
}

} // namespace XER::UI::Widgets
