#ifndef XER_UI_WIDGETS_ACTIVITY_HEATMAP_H
#define XER_UI_WIDGETS_ACTIVITY_HEATMAP_H

#include <memory>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Activity heatmap — the contribution-graph calendar: columns are
// weeks, rows are days of the week, each cell shaded by intensity.
// The information-densest way to show a year of daily activity at a
// glance. Audio uses: practice/session time per day, render counts,
// edit activity.
//
// Intensity bucketing follows the GitHub convention: five levels
// (none + four quartiles of the non-zero range), because continuous
// alpha makes small values invisible and large ones indistinguishable.
class ActivityHeatmap final : public Widget {
public:
    static std::shared_ptr<ActivityHeatmap> Create();

    // Daily intensities, oldest first; the last entry renders in the
    // bottom-right (today). Weeks fill top-down, Mon..Sun rows.
    void SetDays(std::vector<float> days);
    // Show weekday labels down the left.
    void SetShowLabels(bool show) { show_labels_ = show; Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    ActivityHeatmap();

    std::vector<float> days_;
    bool show_labels_ = true;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_ACTIVITY_HEATMAP_H
