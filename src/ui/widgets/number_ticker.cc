#include "number_ticker.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

NumberTicker::NumberTicker() = default;

std::shared_ptr<NumberTicker> NumberTicker::Create() {
    return std::shared_ptr<NumberTicker>(new NumberTicker());
}

void NumberTicker::SetValue(double value) {
    target_ = value;
}

void NumberTicker::SetValueImmediate(double value) {
    target_ = value;
    displayed_ = value;
    Invalidate();
}

void NumberTicker::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size NumberTicker::GetMinSize() const { return {60.0f, 24.0f}; }
Layout::Size NumberTicker::GetPreferredSize() const { return {120.0f, 32.0f}; }
Layout::Size NumberTicker::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void NumberTicker::Tick(double dt_seconds) {
    if (displayed_ == target_) return;
    // Exponential approach: fast when the delta is large, settling as
    // it closes — the digit columns spin fast then click into place,
    // which is exactly the odometer feel. Tau 0.15s lands a typical
    // count-up in well under a second without feeling instant.
    constexpr double kTau = 0.15;
    const double diff = target_ - displayed_;
    displayed_ += diff * (1.0 - std::exp(-dt_seconds / kTau));
    if (std::abs(target_ - displayed_) < 0.5 * std::pow(10.0, -precision_)) {
        displayed_ = target_;
    }
    Invalidate();
}

bool NumberTicker::HandleEvent(const Event&) {
    return false;
}

std::string NumberTicker::Format(double value) const {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", precision_, value);
    return prefix_ + buf + suffix_;
}

void NumberTicker::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    Rendering::TextStyle style;
    style.size = std::min(20.0f, b.height - 8.0f);
    style.weight = 600;
    style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
    const std::string text = Format(displayed_);
    const auto measured = renderer.MeasureText(text, style);
    const float tx = b.x + std::max(0.0f, (b.width - measured.width) * 0.5f);
    const float ty = b.y + (b.height - measured.height) * 0.5f;
    renderer.DrawText(text, {tx, ty, measured.width + 2.0f, measured.height + 2.0f}, style);
}

} // namespace XER::UI::Widgets
