#ifndef XER_UI_WIDGETS_CIRCULAR_PROGRESS_H
#define XER_UI_WIDGETS_CIRCULAR_PROGRESS_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Circular progress — the radial form of the progress bar: a track
// ring with the value arc sweeping clockwise from twelve o'clock.
// Determinate mode shows value/max with an optional percentage label
// in the center; indeterminate mode spins an arc segment (the same
// dual-mode contract as the linear bar, per the APG progressbar
// pattern). Backwards-motion research doesn't apply radially, so the
// indeterminate spinner simply rotates at constant angular speed.
class CircularProgress final : public Widget {
public:
    static std::shared_ptr<CircularProgress> Create();

    void SetValue(float value);       // 0..max; negative = indeterminate
    float GetValue() const { return value_; }
    void SetMax(float max) { max_ = max > 0.0f ? max : 1.0f; Invalidate(); }
    void SetShowLabel(bool show) { show_label_ = show; Invalidate(); }
    // Ring thickness in px.
    void SetThickness(float px) { thickness_ = px > 1.0f ? px : 1.0f; Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    CircularProgress();
    void DrawArc(Rendering::Renderer& renderer, Layout::Point center,
                 float radius, float start_rad, float end_rad,
                 Theme::Color color, float width);

    float value_ = 0.0f;
    float max_ = 1.0f;
    bool show_label_ = true;
    float thickness_ = 5.0f;
    double spin_clock_ = 0.0;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_CIRCULAR_PROGRESS_H
