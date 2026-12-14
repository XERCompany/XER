#ifndef XER_UI_WIDGETS_RANGE_GAUGE_H
#define XER_UI_WIDGETS_RANGE_GAUGE_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Range gauge — a horizontal scale showing where a value sits within
// its contextual range, with colored zones behind the track. The
// insight (from price-intelligence widgets) is that a bare number
// carries no meaning — "62" means nothing until you see it sits near
// the top of its usual range. Audio uses: loudness vs the target
// window (green around -16/-14 LUFS), CPU load vs budget, gain
// reduction vs the compressor's working range, latency vs tolerance.
class RangeGauge final : public Widget {
public:
    struct Zone {
        float from = 0.0f;  // in value units
        float to = 0.0f;
        float r = 0.3f, g = 0.8f, b = 0.3f;  // zone color
    };

    static std::shared_ptr<RangeGauge> Create();

    void SetRange(float min, float max);
    void SetValue(float value);
    float GetValue() const { return value_; }
    void SetZones(std::vector<Zone> zones);
    void SetCaption(std::string caption);
    void SetUnit(std::string unit);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    RangeGauge();

    float min_ = 0.0f;
    float max_ = 1.0f;
    float value_ = 0.0f;
    std::vector<Zone> zones_;
    std::string caption_;
    std::string unit_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_RANGE_GAUGE_H
