#include "typing_indicator.h"

#include <algorithm>
#include <cmath>

#include "motion/motion.h"
#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {

constexpr float kDotSize = 6.0f;
constexpr float kDotGap = 5.0f;
// One full wave per second per dot, staggered by a third of the period —
// slow enough to read as patient, fast enough to read as alive.
constexpr double kPeriod = 1.0;
constexpr double kStagger = kPeriod / 3.0;

} // namespace

TypingIndicator::TypingIndicator() = default;

void TypingIndicator::Tick(double dt_seconds) {
    clock_ += dt_seconds;
    Widget::Tick(dt_seconds);
}

void TypingIndicator::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    renderer.FillRect(b, tokens.surface, tokens.radius_large);

    const float total_width = 3.0f * kDotSize + 2.0f * kDotGap;
    float x = b.x + (b.width - total_width) * 0.5f;
    const float cy = b.y + b.height * 0.5f;

    const bool reduced = Motion::ReducedMotion();
    for (int i = 0; i < 3; ++i) {
        // Triangle-ish bounce: each dot lifts during the first half of
        // its staggered window. Sine abs keeps the motion gravity-like.
        const double phase = std::fmod(clock_ - i * kStagger, kPeriod) / kPeriod;
        const float lift = phase < 0.5
            ? static_cast<float>(std::sin(phase * 2.0 * 3.14159265)) * 3.0f
            : 0.0f;
        Theme::Color dot = tokens.muted;
        // Peak of the bounce also peaks the alpha — the eye tracks the
        // moving dot because it is also the brightest one.
        dot.a = 0.45f + 0.55f * (lift / 3.0f);
        float dy = reduced ? 0.0f : lift;
        if (reduced) {
            // Opacity-only pulse: same rhythm, no translation.
            dot.a = 0.35f + 0.5f * static_cast<float>(
                0.5 + 0.5 * std::sin(phase * 2.0 * 3.14159265));
        }
        renderer.FillRect({x, cy - kDotSize * 0.5f - dy, kDotSize, kDotSize},
                          dot, kDotSize * 0.5f);
        x += kDotSize + kDotGap;
    }
}

} // namespace XER::UI::Widgets
