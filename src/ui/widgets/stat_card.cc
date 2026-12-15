#include "widgets/stat_card.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPadX = 14.0f;
constexpr float kPadY = 12.0f;
constexpr float kLabelHeight = 14.0f;
constexpr float kValueHeight = 30.0f;
constexpr float kFootHeight = 16.0f;
constexpr float kGap = 4.0f;
} // namespace

StatCard::StatCard() = default;

std::shared_ptr<StatCard> StatCard::Create() {
    return std::shared_ptr<StatCard>(new StatCard());
}

void StatCard::SetLabel(std::string label) {
    label_ = std::move(label);
    Invalidate();
}

void StatCard::SetValue(std::string value) {
    value_ = std::move(value);
    Invalidate();
}

void StatCard::SetSubValue(std::string sub_value) {
    sub_value_ = std::move(sub_value);
    Invalidate();
}

void StatCard::SetDelta(float delta_percent) {
    delta_ = delta_percent;
    Invalidate();
}

void StatCard::SetInvertPolarity(bool invert) {
    invert_polarity_ = invert;
    Invalidate();
}

void StatCard::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool StatCard::HandleEvent(const Event&) {
    return false;
}

void StatCard::Render(Rendering::Renderer& renderer,
                      const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    // Card chrome: surface fill with the standard hairline border.
    renderer.FillRect(b, tokens.surface, tokens.radius_medium);
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);

    float y = b.y + kPadY;
    const float x = b.x + kPadX;
    const float w = b.width - 2.0f * kPadX;

    // Label: small, muted — the metric's name.
    Rendering::TextStyle label_style;
    label_style.size = 11.0f;
    label_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &label_style);
    renderer.DrawText(label_, {x, y, w, kLabelHeight}, label_style);
    y += kLabelHeight + kGap;

    // Value: large and heavy — the number the card exists for.
    Rendering::TextStyle value_style;
    value_style.size = 22.0f;
    value_style.weight = 700;
    value_style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &value_style);
    renderer.DrawText(value_, {x, y, w, kValueHeight}, value_style);
    y += kValueHeight + kGap;

    // Footer row: delta badge + comparison sub-value.
    if (!std::isnan(delta_)) {
        const bool up = delta_ >= 0.0f;
        // Good direction depends on the metric: revenue up is green,
        // latency up is red. invert_polarity flips it.
        const bool good = invert_polarity_ ? !up : up;
        Theme::Color delta_color = good
            ? Theme::Color{0.15f, 0.65f, 0.35f, 1.0f}
            : Theme::Color{0.85f, 0.25f, 0.2f, 1.0f};

        char buf[32];
        std::snprintf(buf, sizeof(buf), "%s%.1f%%",
                      up ? "+" : "", static_cast<double>(delta_));
        Rendering::TextStyle delta_style;
        delta_style.size = 11.0f;
        delta_style.weight = 600;
        delta_style.color = delta_color;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &delta_style);

        Rendering::TextStyle measure_style = delta_style;
        const float delta_w =
            renderer.MeasureText(buf, measure_style).width + 4.0f;

        // Arrow glyph before the percentage: a small triangle.
        const float arrow_cx = x + 4.0f;
        const float arrow_cy = y + kFootHeight * 0.5f;
        const float dir = up ? -1.0f : 1.0f;
        for (int i = 0; i < 3; ++i) {
            const float spread = 2.5f - static_cast<float>(i) * 0.8f;
            const float yy = arrow_cy + dir * (static_cast<float>(i) * 1.2f - 1.5f);
            renderer.DrawLine({arrow_cx - spread, yy}, {arrow_cx + spread, yy},
                              delta_color, 1.4f);
        }

        renderer.DrawText(buf,
                          {x + 10.0f, y, delta_w, kFootHeight},
                          delta_style);

        if (!sub_value_.empty()) {
            Rendering::TextStyle sub_style;
            sub_style.size = 11.0f;
            sub_style.color = tokens.muted;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &sub_style);
            renderer.DrawText(sub_value_,
                              {x + 10.0f + delta_w + 6.0f, y,
                               w - delta_w - 16.0f, kFootHeight},
                              sub_style);
        }
    } else if (!sub_value_.empty()) {
        Rendering::TextStyle sub_style;
        sub_style.size = 11.0f;
        sub_style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &sub_style);
        renderer.DrawText(sub_value_, {x, y, w, kFootHeight}, sub_style);
    }
}

Layout::Size StatCard::GetMinSize() const { return {140.0f, 90.0f}; }

Layout::Size StatCard::GetPreferredSize() const {
    return {220.0f, kPadY * 2.0f + kLabelHeight + kValueHeight +
                        kFootHeight + kGap * 2.0f};
}

Layout::Size StatCard::GetMaxSize() const { return {100000.0f, 200.0f}; }

} // namespace XER::UI::Widgets
