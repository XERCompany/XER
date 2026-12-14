#ifndef XER_UI_WIDGETS_UPTIME_BAR_H
#define XER_UI_WIDGETS_UPTIME_BAR_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Uptime bar — the status-page 90-day segmented availability strip:
// one narrow segment per day, green for no incidents, amber degraded,
// red outage, ordered oldest→newest left-to-right with an overall
// percentage. Canonical on every status page (status.io, Better Stack,
// the gauge-ui examples). Hovering a segment surfaces that day's
// label via the host tooltip callback; the ends carry "90 days ago"
// and "Today" captions.
class UptimeBar final : public Widget {
public:
    enum class DayState : int {
        NoIncidents = 0,
        Degraded = 1,
        Outage = 2,
        NoData = 3,
    };

    struct Day {
        DayState state = DayState::NoIncidents;
        std::string label;  // e.g. "Mar 12 — 99.98%"
    };

    static std::shared_ptr<UptimeBar> Create();

    // Oldest first; the rightmost segment is always the most recent.
    void SetDays(std::vector<Day> days);
    void SetOverallPercent(float percent);  // e.g. 99.84
    void SetCaptionLeft(std::string caption);   // default "90 days ago"
    void SetCaptionRight(std::string caption);  // default "Today"

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    UptimeBar();

    std::vector<Day> days_;
    float overall_ = 100.0f;
    std::string caption_left_ = "90 days ago";
    std::string caption_right_ = "Today";
    int hovered_day_ = -1;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_UPTIME_BAR_H
