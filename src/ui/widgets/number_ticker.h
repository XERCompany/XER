#ifndef XER_UI_WIDGETS_NUMBER_TICKER_H
#define XER_UI_WIDGETS_NUMBER_TICKER_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Number ticker — the odometer digit roll: when the value changes,
// each digit column spins through the intermediate digits to the new
// one instead of snapping. The animation reads as continuous change
// (counters going up feel like accumulation, not replacement), which
// is why every dashboard and stat-hero uses it.
//
// Implementation: a single monotonic display value eases toward the
// target exponentially (the spring-free approach that never
// overshoots and self-tunes its duration to the delta); fractional
// positions roll digits naturally because the string is re-rendered
// every frame.
class NumberTicker final : public Widget {
public:
    static std::shared_ptr<NumberTicker> Create();

    void SetValue(double value);  // animates toward it
    void SetValueImmediate(double value);
    double GetValue() const { return target_; }

    void SetPrecision(int decimals) { precision_ = decimals < 0 ? 0 : decimals; Invalidate(); }
    void SetPrefix(std::string prefix) { prefix_ = std::move(prefix); Invalidate(); }
    void SetSuffix(std::string suffix) { suffix_ = std::move(suffix); Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    NumberTicker();
    std::string Format(double value) const;

    double target_ = 0.0;
    double displayed_ = 0.0;
    int precision_ = 0;
    std::string prefix_;
    std::string suffix_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_NUMBER_TICKER_H
