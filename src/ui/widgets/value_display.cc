#include "value_display.h"

#include <algorithm>
#include <cstdio>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

ValueDisplay::ValueDisplay() = default;

std::shared_ptr<ValueDisplay> ValueDisplay::Create() {
    return std::shared_ptr<ValueDisplay>(new ValueDisplay());
}

void ValueDisplay::SetValue(double value, int precision) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", std::clamp(precision, 0, 6), value);
    SetText(buf);
}

void ValueDisplay::SetText(std::string text) {
    if (text != text_) {
        text_ = std::move(text);
        Invalidate();
    }
}

void ValueDisplay::SetUnit(std::string unit) {
    if (unit != unit_) {
        unit_ = std::move(unit);
        Invalidate();
    }
}

void ValueDisplay::SetCaption(std::string caption) {
    if (caption != caption_) {
        caption_ = std::move(caption);
        Invalidate();
    }
}

void ValueDisplay::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size ValueDisplay::GetMinSize() const { return {40.0f, 24.0f}; }
Layout::Size ValueDisplay::GetPreferredSize() const { return {90.0f, 40.0f}; }
Layout::Size ValueDisplay::GetMaxSize() const { return {400.0f, 100.0f}; }

void ValueDisplay::Tick(double) {}

bool ValueDisplay::HandleEvent(const Event&) {
    return false;  // read-only display
}

void ValueDisplay::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    if (bounds_.width < 16.0f || bounds_.height < 12.0f) {
        return;
    }
    const bool enabled = IsEnabled();
    // Recessed LCD well — the reading lives behind glass, not on the
    // panel surface.
    renderer.FillRect(bounds_, tokens.input, 3.0f);
    renderer.StrokeRect(bounds_, tokens.border, 1.0f, 3.0f);

    const bool has_caption = !caption_.empty();
    const float pad = 6.0f;
    const Layout::Rect inner{bounds_.x + pad, bounds_.y + 2.0f,
                             bounds_.width - 2.0f * pad,
                             bounds_.height - 4.0f};

    // Caption above in small muted type when present; the reading fills
    // what remains.
    float value_y = inner.y;
    float value_h = inner.height;
    if (has_caption) {
        Rendering::TextStyle cap_style;
        cap_style.size = 8.5f;
        cap_style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &cap_style);
        renderer.DrawText(caption_, {inner.x, inner.y, inner.width, 10.0f},
                          cap_style);
        value_y += 11.0f;
        value_h -= 11.0f;
    }

    Rendering::TextStyle value_style;
    value_style.size = std::min(16.0f, value_h * 0.8f);
    value_style.color = enabled ? tokens.foreground : tokens.disabled;
    value_style.weight = 500;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &value_style);

    std::string full = text_;
    if (!unit_.empty()) {
        full += " " + unit_;
    }
    const auto measured = renderer.MeasureText(full, value_style);
    // Right-aligned — numeric readouts align on the units digit so
    // changing values don't shift the decimal point laterally.
    const float tx = std::max(inner.x, inner.x + inner.width - measured.width);
    renderer.DrawText(full,
                      {tx, value_y + std::max(0.0f, (value_h - measured.height) * 0.5f),
                       measured.width + 1.0f, measured.height + 1.0f},
                      value_style);
}

std::string ValueDisplay::GetDebugText() const {
    return "ValueDisplay " + text_;
}

} // namespace XER::UI::Widgets
