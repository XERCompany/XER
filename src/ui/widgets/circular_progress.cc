#include "circular_progress.h"
#include "style/style_values.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

CircularProgress::CircularProgress() = default;

std::shared_ptr<CircularProgress> CircularProgress::Create() {
    return std::shared_ptr<CircularProgress>(new CircularProgress());
}

void CircularProgress::SetValue(float value) {
    value_ = value;
    Invalidate();
}

void CircularProgress::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size CircularProgress::GetMinSize() const { return {32.0f, 32.0f}; }
Layout::Size CircularProgress::GetPreferredSize() const { return {64.0f, 64.0f}; }
Layout::Size CircularProgress::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void CircularProgress::Tick(double dt_seconds) {
    if (value_ < 0.0f) {
        // Indeterminate: constant angular velocity, ~1 revolution/sec.
        spin_clock_ += dt_seconds;
        Invalidate();
    }
}

bool CircularProgress::HandleEvent(const Event&) {
    return false;
}

void CircularProgress::DrawArc(Rendering::Renderer& renderer, Layout::Point center,
                               float radius, float start_rad, float end_rad,
                               Theme::Color color, float width) {
    // Segment density follows the arc length so small radii don't
    // polygon-out and large ones don't waste lines.
    const float span = end_rad - start_rad;
    const int segments = std::max(4, static_cast<int>(std::abs(span) * radius * 0.5f));
    for (int i = 0; i < segments; ++i) {
        const float a0 = start_rad + span * static_cast<float>(i) / segments;
        const float a1 = start_rad + span * static_cast<float>(i + 1) / segments;
        renderer.DrawLine({center.x + std::cos(a0) * radius, center.y + std::sin(a0) * radius},
                          {center.x + std::cos(a1) * radius, center.y + std::sin(a1) * radius},
                          color, width);
    }
}

void CircularProgress::Render(Rendering::Renderer& renderer,
                              const Theme::Tokens& tokens) {
    // CSS bridge: accent-color retints the arc, same role as the
    // property plays for native progress elements.
    Theme::Color accent_color = tokens.accent;
    if (const auto computed = GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        if (css.accent) accent_color = *css.accent;
    }

    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;

    const float size = std::min(b.width, b.height);
    const Layout::Point center{b.x + b.width * 0.5f, b.y + b.height * 0.5f};
    const float radius = size * 0.5f - thickness_ * 0.5f - 1.0f;
    if (radius <= 2.0f) return;

    constexpr float kStart = -1.5707963f;  // twelve o'clock
    constexpr float kTau = 6.2831853f;

    // Track ring.
    Theme::Color track = tokens.border;
    track.a *= 0.4f;
    DrawArc(renderer, center, radius, 0.0f, kTau, track, thickness_);

    if (value_ >= 0.0f) {
        // Determinate.
        const float frac = std::clamp(value_ / max_, 0.0f, 1.0f);
        if (frac > 0.0f) {
            DrawArc(renderer, center, radius, kStart, kStart + frac * kTau,
                    accent_color, thickness_);
        }
        if (show_label_ && size >= 40.0f) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%d%%", static_cast<int>(frac * 100.0f + 0.5f));
            Rendering::TextStyle style;
            style.size = std::min(13.0f, radius * 0.55f);
            style.weight = 600;
            style.color = tokens.foreground;
            const auto measured = renderer.MeasureText(buf, style);
            renderer.DrawText(buf, {center.x - measured.width * 0.5f,
                                    center.y - measured.height * 0.5f,
                                    measured.width + 2.0f, measured.height + 2.0f}, style);
        }
    } else {
        // Indeterminate: a 100-degree arc sweeping around.
        const float head = static_cast<float>(std::fmod(spin_clock_ * kTau, kTau)) + kStart;
        DrawArc(renderer, center, radius, head, head + 1.75f, accent_color, thickness_);
    }
}

} // namespace XER::UI::Widgets
