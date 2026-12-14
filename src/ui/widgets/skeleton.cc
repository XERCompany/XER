#include "skeleton.h"

#include <cmath>

#include "motion/motion.h"
#include "rendering/renderer.h"
#include "theme/tokens.h"

namespace XER::UI::Widgets {

Skeleton::Skeleton(float width, float height, Variant variant)
    : width_(width)
    , height_(height)
    , variant_(variant) {
}

void Skeleton::SetSize(float width, float height) {
    if (width_ == width && height_ == height) {
        return;
    }
    width_ = width;
    height_ = height;
    Invalidate();
    RequestLayout();
}

void Skeleton::SetVariant(Variant variant) {
    if (variant_ == variant) {
        return;
    }
    variant_ = variant;
    Invalidate();
}

void Skeleton::Tick(double dt_seconds) {
    if (!IsEffectivelyVisible()) {
        return;
    }
    age_ += static_cast<float>(dt_seconds);
    if (!Motion::ReducedMotion()) {
        shimmer_t_ += static_cast<float>(dt_seconds);
    }
    // Keep invalidating while the fade-in or the shimmer still animates.
    Invalidate();
}

void Skeleton::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    // Guillermo Rauch's deferred-spinner rule, applied to skeletons:
    // fast loads should feel instant, so the placeholder stays invisible
    // through a grace period (~250ms) and then fades in. A skeleton that
    // flashes for 150ms reads as a glitch, not as progress.
    constexpr float kAppearDelay = 0.25f;
    constexpr float kFadeIn = 0.15f;
    const float shown_t = age_ - kAppearDelay;
    if (shown_t <= 0.0f) {
        return;
    }
    const float alpha = std::min(1.0f, shown_t / kFadeIn);

    const auto bounds = GetBounds();
    const float radius = variant_ == Variant::Text ? bounds.height * 0.5f : tokens.radius_small;
    Theme::Color body = tokens.secondary;
    body.a *= alpha;
    renderer.FillRect(bounds, body, radius);
    // Shimmer band sweeping left to right, ~1.8s per pass.
    const float band_width = bounds.width * 0.4f;
    if (band_width > 0.0f && bounds.width > 0.0f) {
        const float speed = (bounds.width + band_width) / 1.8f;
        const float offset = static_cast<float>(std::fmod(
            shimmer_t_ * speed,
            static_cast<double>(bounds.width + band_width))) - band_width;
        Theme::Color band = tokens.hover;
        band.a *= alpha;
        renderer.FillRect(
            Layout::Rect{bounds.x + offset, bounds.y, band_width, bounds.height},
            band,
            radius
        );
    }
}

void Skeleton::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool Skeleton::HandleEvent(const Event&) {
    return false;
}

Layout::Size Skeleton::GetMinSize() const {
    return {width_, height_};
}

Layout::Size Skeleton::GetPreferredSize() const {
    return {width_ > 0.0f ? width_ : 200.0f, height_ > 0.0f ? height_ : 16.0f};
}

Layout::Size Skeleton::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
