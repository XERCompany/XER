#include "progress.h"

#include <algorithm>
#include <cmath>

#include "motion/motion.h"
#include "rendering/renderer.h"
#include "theme/tokens.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

Progress::Progress(float value) : value_(std::clamp(value, 0.0f, 1.0f)) {
    SetFocusable(false);
    shown_.Set(value_);
}

void Progress::SetValue(float value) {
    const float clamped = std::clamp(value, 0.0f, 1.0f);
    if (clamped == value_) {
        return;
    }
    value_ = clamped;
    Invalidate();
}

float Progress::GetValue() const {
    return value_;
}

void Progress::Tick(double dt_seconds) {
    if (!IsEffectivelyVisible()) {
        return;
    }
    if (shown_.to != value_) {
        shown_.Set(value_, 0.25f);
    }
    shown_.Update(static_cast<float>(dt_seconds));
    if (shown_.Active()) {
        Invalidate();
    }
    rib_clock_ += dt_seconds;
    if (value_ > 0.0f && value_ < 1.0f) {
        Invalidate();
    }
}

void Progress::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    // CSS bridge: accent-color retints the indicator, same role as the
    // property plays for native progress elements.
    Theme::Color accent_color = tokens.accent;
    if (const auto computed = GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        if (css.accent) accent_color = *css.accent;
    }

    const auto bounds = GetBounds();
    const float radius = bounds.height / 2.0f;
    const float shown = shown_.Value();
    renderer.FillRect(bounds, tokens.secondary, radius);
    if (shown > 0.0f) {
        // Accent fill reads as "work in progress" in editor dark themes.
        const Layout::Rect fill{bounds.x, bounds.y,
                                bounds.width * shown, bounds.height};
        renderer.FillRect(fill, IsEnabled() ? accent_color : tokens.muted,
                          radius);
        // Backwards-moving diagonal ribbing inside the fill — Harrison's
        // CHI'10 result: ribs drifting against the progress direction
        // measurably shorten perceived duration (~11%) versus a solid
        // bar, the strongest effect of the tested augmentations.
        if (IsEnabled() && !Motion::ReducedMotion() && fill.width > 8.0f) {
            Theme::Color rib{1.0f, 1.0f, 1.0f, 0.10f};
            const float spacing = bounds.height * 1.6f;
            const float drift = static_cast<float>(
                std::fmod(rib_clock_ * spacing * 1.5, spacing));
            renderer.PushClip(fill);
            const float lean = bounds.height * 0.6f;  // diagonal slant
            for (float x = fill.x - spacing; x < fill.x + fill.width + spacing;
                 x += spacing) {
                const float rx = x + drift;  // positive drift = backwards
                renderer.DrawLine({rx, fill.y + fill.height},
                                  {rx + lean, fill.y}, rib, bounds.height * 0.35f);
            }
            renderer.PopClip();
        }
    }
}

void Progress::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool Progress::HandleEvent(const Event&) {
    return false;
}

Layout::Size Progress::GetMinSize() const {
    return {0.0f, 4.0f};
}

Layout::Size Progress::GetPreferredSize() const {
    return {120.0f, 8.0f};
}

Layout::Size Progress::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
