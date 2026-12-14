#ifndef XER_UI_WIDGETS_SEGMENTED_METER_H
#define XER_UI_WIDGETS_SEGMENTED_METER_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Segmented meter — one horizontal track split into proportional
// colored segments for part-to-whole breakdowns: memory allocation
// (wired/app/cached/free), disk usage by bucket, a mix of request
// types. Segments fill proportionally to their values against a total
// (defaulting to their sum); the remainder shows as track. Optional
// legend rows beneath, colors auto-assigned when unspecified.
class SegmentedMeter final : public Widget {
public:
    struct Segment {
        std::string label;
        float value = 0.0f;
        // Negative components mean "auto-assign from the chart palette".
        float r = -1.0f, g = -1.0f, b = -1.0f;
    };

    static std::shared_ptr<SegmentedMeter> Create();

    void SetSegments(std::vector<Segment> segments);
    void SetTotal(float total);  // <= 0 → sum of segments
    void SetShowLegend(bool show);
    void SetUnit(std::string unit);  // legend value suffix, e.g. "GB"

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    SegmentedMeter();

    std::vector<Segment> segments_;
    float total_ = 0.0f;
    bool show_legend_ = true;
    std::string unit_;
    // Widths animate in on first paint — change reads as motion, not
    // replacement.
    float anim_ = 0.0f;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_SEGMENTED_METER_H
