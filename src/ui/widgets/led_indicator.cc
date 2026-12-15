#include "led_indicator.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

LedIndicator::LedIndicator() = default;

std::shared_ptr<LedIndicator> LedIndicator::Create() {
    return std::shared_ptr<LedIndicator>(new LedIndicator());
}

void LedIndicator::SetOn(bool on) {
    if (on != on_) {
        on_ = on;
        Invalidate();
    }
}

void LedIndicator::SetIntensity(float intensity) {
    const float clamped = std::clamp(intensity, 0.0f, 1.0f);
    if (std::fabs(clamped - intensity_) > 0.01f) {
        intensity_ = clamped;
        Invalidate();
    }
}

void LedIndicator::SetColor(float r, float g, float b) {
    color_r_ = std::clamp(r, 0.0f, 1.0f);
    color_g_ = std::clamp(g, 0.0f, 1.0f);
    color_b_ = std::clamp(b, 0.0f, 1.0f);
    Invalidate();
}

void LedIndicator::SetBlinking(bool blinking) {
    blinking_ = blinking;
}

void LedIndicator::SetCaption(std::string caption) {
    caption_ = std::move(caption);
    Invalidate();
}

void LedIndicator::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size LedIndicator::GetMinSize() const { return {10.0f, 10.0f}; }
Layout::Size LedIndicator::GetPreferredSize() const {
    return caption_.empty() ? Layout::Size{14.0f, 14.0f} : Layout::Size{60.0f, 18.0f};
}
Layout::Size LedIndicator::GetMaxSize() const { return {400.0f, 60.0f}; }

void LedIndicator::Tick(double dt_seconds) {
    if (blinking_ && on_) {
        const int prev = static_cast<int>(blink_clock_ * 2.0);
        blink_clock_ += dt_seconds;
        if (static_cast<int>(blink_clock_ * 2.0) != prev) {
            Invalidate();
        }
    }
}

bool LedIndicator::HandleEvent(const Event&) {
    return false;  // display-only
}

void LedIndicator::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    const float size = std::min(bounds_.height, caption_.empty() ? bounds_.width : 14.0f);
    if (size < 4.0f) {
        return;
    }
    const float cx = bounds_.x + size * 0.5f;
    const float cy = bounds_.y + size * 0.5f;
    const float radius = size * 0.32f;

    // Effective intensity: boolean state or analog drive, modulated by
    // the blink phase.
    float lit = std::max(on_ ? 1.0f : 0.0f, intensity_);
    if (blinking_ && on_ && static_cast<int>(blink_clock_ * 2.0) % 2 == 1) {
        lit = 0.0f;
    }

    if (!IsEnabled()) {
        lit = 0.0f;
    }

    // Bezel — the recessed ring the lamp sits in.
    renderer.FillRect({cx - size * 0.45f, cy - size * 0.45f, size * 0.9f, size * 0.9f},
                      tokens.border, size * 0.45f);

    // Unlit glass: darkened version of the hue — real LEDs show their
    // color even off because the plastic is tinted.
    Theme::Color glass{color_r_ * 0.25f, color_g_ * 0.25f, color_b_ * 0.25f, 1.0f};
    renderer.FillRect({cx - radius, cy - radius, radius * 2.0f, radius * 2.0f},
                      glass, radius);

    if (lit > 0.01f) {
        // Bloom halo first (larger, translucent), then the hot core —
        // the halo is what makes a lit LED readable across the room.
        Theme::Color halo{color_r_, color_g_, color_b_, 0.35f * lit};
        renderer.FillRect({cx - radius * 1.8f, cy - radius * 1.8f,
                           radius * 3.6f, radius * 3.6f}, halo, radius * 1.8f);
        Theme::Color core{color_r_, color_g_, color_b_, lit};
        renderer.FillRect({cx - radius, cy - radius, radius * 2.0f, radius * 2.0f},
                          core, radius);
        // Specular dot — the glass highlight.
        Theme::Color spec{1.0f, 1.0f, 1.0f, 0.5f * lit};
        const float sr = radius * 0.3f;
        renderer.FillRect({cx - radius * 0.45f - sr * 0.5f, cy - radius * 0.5f - sr * 0.5f,
                           sr, sr}, spec, sr * 0.5f);
    }

    if (!caption_.empty()) {
        Rendering::TextStyle style;
        style.size = 10.0f;
        style.color = tokens.muted;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
        renderer.DrawText(caption_,
                          {bounds_.x + size + 4.0f, bounds_.y,
                           bounds_.width - size - 4.0f, bounds_.height},
                          style);
    }
}

std::string LedIndicator::GetDebugText() const {
    return "LedIndicator " + std::string(on_ ? "on" : "off");
}

} // namespace XER::UI::Widgets
