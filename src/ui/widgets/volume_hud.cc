#include "volume_hud.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr double kHoldSeconds = 1.4;    // fully visible
constexpr double kFadeSeconds = 0.4;    // then fade out
constexpr float kHudWidth = 200.0f;
constexpr float kHudHeight = 56.0f;
} // namespace

VolumeHud::VolumeHud() = default;

std::shared_ptr<VolumeHud> VolumeHud::Create() {
    return std::shared_ptr<VolumeHud>(new VolumeHud());
}

void VolumeHud::ShowLevel(float level, bool muted) {
    level_ = std::clamp(level, 0.0f, 1.0f);
    muted_ = muted;
    visible_clock_ = 0.0;
    Invalidate();
}

void VolumeHud::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size VolumeHud::GetMinSize() const { return {0.0f, 0.0f}; }
Layout::Size VolumeHud::GetPreferredSize() const { return {100000.0f, 100000.0f}; }
Layout::Size VolumeHud::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void VolumeHud::Tick(double dt_seconds) {
    if (visible_clock_ < 0.0) return;
    visible_clock_ += dt_seconds;
    if (visible_clock_ > kHoldSeconds + kFadeSeconds) {
        visible_clock_ = -1.0;
    }
    Invalidate();
}

bool VolumeHud::HandleEvent(const Event&) {
    // Fully transparent to input — an HUD must never swallow a click.
    return false;
}

void VolumeHud::Render(Rendering::Renderer& renderer,
                       const Theme::Tokens& tokens) {
    if (visible_clock_ < 0.0) return;
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    float alpha = 1.0f;
    if (visible_clock_ > kHoldSeconds) {
        alpha = 1.0f - static_cast<float>((visible_clock_ - kHoldSeconds) / kFadeSeconds);
    }

    // Centered toward the bottom third, where macOS puts it — out of
    // the content's way.
    const float x = b.x + (b.width - kHudWidth) * 0.5f;
    const float y = b.y + b.height * 0.72f;
    const Layout::Rect hud{x, y, kHudWidth, kHudHeight};

    Theme::Color bg{0.06f, 0.06f, 0.08f, 0.85f * alpha};
    renderer.FillRect(hud, bg, tokens.radius_large);

    // Speaker glyph: cone + arcs, or cone + x when muted.
    const float gx = hud.x + 20.0f;
    const float gy = hud.y + hud.height * 0.5f;
    Theme::Color glyph{1.0f, 1.0f, 1.0f, 0.9f * alpha};
    renderer.FillRect({gx, gy - 3.0f, 4.0f, 6.0f}, glyph, 1.0f);
    renderer.DrawLine({gx + 4.0f, gy - 3.0f}, {gx + 9.0f, gy - 7.0f}, glyph, 2.0f);
    renderer.DrawLine({gx + 9.0f, gy - 7.0f}, {gx + 9.0f, gy + 7.0f}, glyph, 2.0f);
    renderer.DrawLine({gx + 9.0f, gy + 7.0f}, {gx + 4.0f, gy + 3.0f}, glyph, 2.0f);
    if (muted_) {
        renderer.DrawLine({gx + 13.0f, gy - 4.0f}, {gx + 19.0f, gy + 4.0f}, glyph, 1.8f);
        renderer.DrawLine({gx + 19.0f, gy - 4.0f}, {gx + 13.0f, gy + 4.0f}, glyph, 1.8f);
    } else {
        for (int arc = 0; arc < 2; ++arc) {
            const float r = 5.0f + arc * 4.0f;
            const Layout::Point c{gx + 9.0f, gy};
            for (int i = 0; i < 5; ++i) {
                const float a0 = -0.7f + i * 0.28f;
                const float a1 = a0 + 0.28f;
                renderer.DrawLine({c.x + std::cos(a0) * r, c.y + std::sin(a0) * r},
                                  {c.x + std::cos(a1) * r, c.y + std::sin(a1) * r},
                                  glyph, 1.4f);
            }
        }
    }

    // Segmented level bar.
    const float bar_x = hud.x + 48.0f;
    const float bar_w = hud.width - 48.0f - 16.0f;
    const float seg_gap = 2.0f;
    const float seg_w = (bar_w - seg_gap * (segments_ - 1)) / segments_;
    const float bar_y = gy - 4.0f;
    const int lit = muted_ ? 0 : static_cast<int>(level_ * segments_ + 0.5f);
    for (int s = 0; s < segments_; ++s) {
        const float sx = bar_x + s * (seg_w + seg_gap);
        Theme::Color seg = s < lit
            ? Theme::Color{1.0f, 1.0f, 1.0f, 0.95f * alpha}
            : Theme::Color{1.0f, 1.0f, 1.0f, 0.18f * alpha};
        renderer.FillRect({sx, bar_y, seg_w, 8.0f}, seg, 1.5f);
    }
}

} // namespace XER::UI::Widgets
