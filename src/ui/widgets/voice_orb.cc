#include "voice_orb.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

VoiceOrb::VoiceOrb() = default;

std::shared_ptr<VoiceOrb> VoiceOrb::Create() {
    return std::shared_ptr<VoiceOrb>(new VoiceOrb());
}

void VoiceOrb::SetLevel(float level) {
    level_ = std::clamp(level, 0.0f, 1.0f);
}

void VoiceOrb::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size VoiceOrb::GetMinSize() const { return {32.0f, 32.0f}; }
Layout::Size VoiceOrb::GetPreferredSize() const { return {96.0f, 96.0f}; }
Layout::Size VoiceOrb::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void VoiceOrb::Tick(double dt_seconds) {
    // Asymmetric ballistics: attack fast so speech onset reads
    // immediately, release slow so the orb settles rather than
    // snapping off between words.
    const float tau = level_ > smooth_level_ ? 0.03f : 0.3f;
    smooth_level_ += (level_ - smooth_level_) *
        (1.0f - std::exp(-static_cast<float>(dt_seconds) / tau));

    // Idle breathing — a slow 4s cycle so the orb is visibly alive
    // even in silence; a static circle reads as a dead indicator.
    phase_ += dt_seconds;
    Invalidate();
}

bool VoiceOrb::HandleEvent(const Event&) {
    return false;
}

void VoiceOrb::Render(Rendering::Renderer& renderer,
                      const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    const float size = std::min(b.width, b.height);
    const Layout::Point center{b.x + b.width * 0.5f, b.y + b.height * 0.5f};

    // Hue-driven color identity; state modulates saturation — listening
    // cooler, speaking full.
    const float hue = hue_ - std::floor(hue_);
    auto hsv = [](float h, float s, float v, float a) {
        auto channel = [h, s, v](int n) -> float {
            const float k = std::fmod(static_cast<float>(n) + h * 6.0f, 6.0f);
            return v - v * s * std::max(0.0f, std::min({k, 4.0f - k, 1.0f}));
        };
        return Theme::Color{channel(5), channel(3), channel(1), a};
    };

    // Effective energy: audio level plus the state baseline plus idle
    // breath. Speaking pushes baseline up; idle barely breathes.
    float baseline = 0.0f;
    float breath_amount = 0.06f;
    switch (state_) {
    case State::Idle:      baseline = 0.08f; break;
    case State::Listening: baseline = 0.2f;  break;
    case State::Speaking:  baseline = 0.35f; breath_amount = 0.02f; break;
    }
    const float breath = std::sin(static_cast<float>(phase_) * 1.5707963f) * breath_amount;
    const float energy = std::clamp(baseline + smooth_level_ * 0.65f + breath, 0.0f, 1.0f);

    const float base_radius = size * 0.22f;
    const float radius = base_radius * (0.85f + energy * 0.5f);

    // Layered radial falloff: outer bloom, mid glow, core — concentric
    // circles with decreasing alpha read as emitted light. Ring
    // segments because the renderer is line-based.
    auto ring = [&](float r, Theme::Color color, float width) {
        const int segments = std::max(16, static_cast<int>(r * 1.5f));
        for (int i = 0; i < segments; ++i) {
            const float a0 = static_cast<float>(i) / segments * 6.2831853f;
            const float a1 = static_cast<float>(i + 1) / segments * 6.2831853f;
            renderer.DrawLine({center.x + std::cos(a0) * r, center.y + std::sin(a0) * r},
                              {center.x + std::cos(a1) * r, center.y + std::sin(a1) * r},
                              color, width);
        }
    };

    const float sat = state_ == State::Speaking ? 0.85f : 0.6f;
    // Bloom rings outside-in.
    for (int layer = 4; layer >= 1; --layer) {
        const float r = radius * (1.0f + layer * 0.28f);
        ring(r, hsv(hue, sat, 0.9f, 0.05f + energy * 0.04f), 3.0f);
    }
    // Core body: filled circle approximated by concentric rings.
    for (float r = radius; r > 1.0f; r -= 2.5f) {
        const float t = r / radius;
        ring(r, hsv(hue, sat * t + 0.1f, 0.95f - (1.0f - t) * 0.3f, 0.9f), 2.6f);
    }
    // Bright specular offset — the sphere illusion.
    ring(radius * 0.4f, hsv(hue, 0.2f, 1.0f, 0.35f), 2.0f);
}

} // namespace XER::UI::Widgets
