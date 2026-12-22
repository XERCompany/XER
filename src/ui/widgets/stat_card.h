#ifndef XER_UI_WIDGETS_STAT_CARD_H
#define XER_UI_WIDGETS_STAT_CARD_H

#include <limits>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Stat card — the dashboard KPI primitive: a small label on top, a
// large value beneath, and a delta badge comparing against the
// previous period ("+8.4% vs last month"). Ubiquitous across every
// analytics dashboard surveyed in the registry (evilcharts, facades,
// audioui). Positive deltas read green, negative red; the polarity
// can be inverted for metrics where down is good (latency, errors).
class StatCard final : public Widget {
public:
    static std::shared_ptr<StatCard> Create();

    void SetLabel(std::string label);
    void SetValue(std::string value);
    void SetSubValue(std::string sub_value);  // e.g. "11,512 last month"
    // delta in percent points; NaN hides the badge.
    void SetDelta(float delta_percent);
    // latency/error metrics: a decrease is the good direction.
    void SetInvertPolarity(bool invert);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    StatCard();

    std::string label_;
    std::string value_;
    std::string sub_value_;
    float delta_ = std::numeric_limits<float>::quiet_NaN();  // hidden
    bool invert_polarity_ = false;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_STAT_CARD_H
