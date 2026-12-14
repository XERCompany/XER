#ifndef XER_UI_WIDGETS_LED_INDICATOR_H
#define XER_UI_WIDGETS_LED_INDICATOR_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// LED indicator — the boolean/analog status light (audio-ui LED
// model): clip lights on meters, signal-present lamps, record-armed
// dots. Rendered with the classic hardware look — a lit LED glows
// beyond its own bezel (the bloom halo is what makes real LEDs
// readable at a glance), an unlit one is a darkened glass bubble.
//
// Two drive modes: boolean SetOn, or analog SetIntensity for
// level-following lamps (soft clip warning, correlation metering).
// Blinking states (recording standby, error) run on Tick.
class LedIndicator final : public Widget {
public:
    static std::shared_ptr<LedIndicator> Create();

    void SetOn(bool on);
    bool IsOn() const { return on_; }
    // Analog drive 0..1 — overrides the boolean state visually.
    void SetIntensity(float intensity);

    void SetColor(float r, float g, float b);  // lit hue, 0..1 channels
    void SetBlinking(bool blinking);           // ~2 Hz when on
    void SetCaption(std::string caption);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

    std::string GetDebugText() const override;

private:
    LedIndicator();

    bool on_ = false;
    float intensity_ = 0.0f;
    float color_r_ = 1.0f, color_g_ = 0.25f, color_b_ = 0.2f;  // clip red default
    bool blinking_ = false;
    double blink_clock_ = 0.0;
    std::string caption_;
    Layout::Rect bounds_{};
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_LED_INDICATOR_H
