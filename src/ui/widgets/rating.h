#ifndef XER_UI_WIDGETS_RATING_H
#define XER_UI_WIDGETS_RATING_H

#include <functional>
#include <memory>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Rating — the star-row input/display control. Display mode shows a
// fractional fill; interactive mode sets whole or half stars from the
// click position within the star (the half-star-on-left-half
// convention every storefront uses). Keyboard arrows step by the
// configured increment.
class Rating final : public Widget {
public:
    static std::shared_ptr<Rating> Create();

    void SetValue(float value);          // 0..max
    float GetValue() const { return value_; }
    void SetMax(int max) { max_ = max > 0 ? max : 5; Invalidate(); }
    void SetReadOnly(bool read_only) { read_only_ = read_only; SetFocusable(!read_only); Invalidate(); }
    // 1.0 = whole stars only, 0.5 = half stars (the storefront default).
    void SetStep(float step) { step_ = step > 0.0f ? step : 1.0f; }
    void SetOnChanged(std::function<void(float)> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    Rating();
    void DrawStar(Rendering::Renderer& renderer, Layout::Point center,
                  float radius, float fill_fraction, const Theme::Tokens& tokens);

    float value_ = 0.0f;
    int max_ = 5;
    float step_ = 0.5f;
    bool read_only_ = false;
    std::function<void(float)> on_changed_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_RATING_H
