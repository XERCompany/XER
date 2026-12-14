#ifndef XER_UI_WIDGETS_COMPARE_SLIDER_H
#define XER_UI_WIDGETS_COMPARE_SLIDER_H

#include <functional>
#include <memory>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Compare slider — the before/after wipe: two layers stacked in one
// frame, a draggable vertical divider revealing the left layer on one
// side and the right layer on the other. The standard control for
// image/video processing comparisons (noise reduction on/off, color
// grade before/after, compression artifacts).
//
// The layers are painted by host callbacks so the widget stays
// content-agnostic — video frames, audio waveforms, or any pair of
// renderings. Keyboard arrows move the divider in fine steps for
// pixel-level comparison.
class CompareSlider final : public Widget {
public:
    static std::shared_ptr<CompareSlider> Create();

    // Both callbacks receive the renderer and the exposed sub-rect
    // they should paint into (already clipped to their side of the
    // divider).
    using PaintCallback = std::function<void(Rendering::Renderer&, const Layout::Rect&)>;
    void SetLayers(PaintCallback paint_left, PaintCallback paint_right);

    // Divider position 0..1 (0 = all right layer, 1 = all left).
    void SetPosition(float position);
    float GetPosition() const { return position_; }
    void SetOnPositionChanged(std::function<void(float)> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    CompareSlider();

    PaintCallback paint_left_;
    PaintCallback paint_right_;
    float position_ = 0.5f;
    bool dragging_ = false;
    std::function<void(float)> on_position_changed_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_COMPARE_SLIDER_H
