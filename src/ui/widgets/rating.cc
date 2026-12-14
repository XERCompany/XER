#include "rating.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kStarSize = 18.0f;
constexpr float kStarGap = 4.0f;
} // namespace

Rating::Rating() {
    SetFocusable(true);
}

std::shared_ptr<Rating> Rating::Create() {
    return std::shared_ptr<Rating>(new Rating());
}

void Rating::SetValue(float value) {
    const float clamped = std::clamp(value, 0.0f, static_cast<float>(max_));
    if (clamped == value_) return;
    value_ = clamped;
    Invalidate();
}

void Rating::SetOnChanged(std::function<void(float)> callback) {
    on_changed_ = std::move(callback);
}

void Rating::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size Rating::GetMinSize() const {
    return {max_ * (kStarSize + kStarGap), kStarSize + 4.0f};
}
Layout::Size Rating::GetPreferredSize() const { return GetMinSize(); }
Layout::Size Rating::GetMaxSize() const { return GetMinSize(); }

void Rating::Tick(double) {}

bool Rating::HandleEvent(const Event& event) {
    if (read_only_) return false;
    const auto b = GetBounds();

    auto value_at = [&](Layout::Point p) -> float {
        const float stride = kStarSize + kStarGap;
        const int star = static_cast<int>((p.x - b.x) / stride);
        if (star < 0 || star >= max_) return -1.0f;
        const float frac = (p.x - b.x - star * stride) / kStarSize;
        // Left half of the star rounds to a half, right half to the
        // whole — the half-star selection convention.
        const float part = step_ < 1.0f ? (frac < 0.5f ? 0.5f : 1.0f) : 1.0f;
        return static_cast<float>(star) + part;
    };

    switch (event.type) {
    case Event::Type::Click: {
        if (!b.Contains(event.position)) return false;
        const float v = value_at(event.position);
        if (v < 0.0f) return false;
        // Clicking the current value clears to zero — the storefront
        // undo idiom.
        SetValue(v == value_ ? 0.0f : v);
        if (on_changed_) on_changed_(value_);
        return true;
    }
    case Event::Type::KeyDown: {
        if (event.key == KeyCode::ArrowRight || event.key == KeyCode::ArrowUp) {
            SetValue(value_ + step_);
        } else if (event.key == KeyCode::ArrowLeft || event.key == KeyCode::ArrowDown) {
            SetValue(value_ - step_);
        } else if (event.key == KeyCode::Home) {
            SetValue(0.0f);
        } else if (event.key == KeyCode::End) {
            SetValue(static_cast<float>(max_));
        } else {
            return false;
        }
        if (on_changed_) on_changed_(value_);
        return true;
    }
    default:
        return false;
    }
}

void Rating::DrawStar(Rendering::Renderer& renderer, Layout::Point center,
                      float radius, float fill_fraction,
                      const Theme::Tokens& tokens) {
    // Five-pointed star as line segments, then a fill approximation
    // for the rated fraction: full star for fraction 1, left-half
    // shading for 0.5 — the universally read rendering.
    constexpr int kPoints = 5;
    Layout::Point outer[kPoints];
    Layout::Point inner[kPoints];
    for (int i = 0; i < kPoints; ++i) {
        const float ao = -1.5707963f + i * 2.0f * 3.14159265f / kPoints;
        const float ai = ao + 3.14159265f / kPoints;
        outer[i] = {center.x + std::cos(ao) * radius, center.y + std::sin(ao) * radius};
        inner[i] = {center.x + std::cos(ai) * radius * 0.45f,
                    center.y + std::sin(ai) * radius * 0.45f};
    }
    // Fill: approximate the star body with a fan of thick lines from
    // the center to the outline — at 18px the eye reads it as solid.
    Theme::Color fill_color{0.98f, 0.75f, 0.1f, 1.0f};  // storefront amber
    Theme::Color empty = tokens.border;
    const float cx_fill = center.x - radius + fill_fraction * radius * 2.0f;
    for (int i = 0; i < kPoints; ++i) {
        const int j = (i + 1) % kPoints;
        Layout::Point verts[4] = {outer[i], inner[i], outer[j], inner[j]};
        for (const auto& v : verts) {
            const bool lit = v.x <= cx_fill;
            renderer.DrawLine(center, v, lit && fill_fraction > 0.0f ? fill_color : empty, 2.5f);
        }
    }
    // Outline pass so the star shape reads crisply.
    for (int i = 0; i < kPoints; ++i) {
        const int j = (i + 1) % kPoints;
        renderer.DrawLine(outer[i], inner[i], empty, 1.0f);
        renderer.DrawLine(inner[i], outer[j], empty, 1.0f);
    }
}

void Rating::Render(Rendering::Renderer& renderer,
                    const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;
    const float stride = kStarSize + kStarGap;
    const float cy = b.y + b.height * 0.5f;
    for (int i = 0; i < max_; ++i) {
        const float cx = b.x + i * stride + kStarSize * 0.5f;
        const float star_fill = std::clamp(value_ - static_cast<float>(i), 0.0f, 1.0f);
        DrawStar(renderer, {cx, cy}, kStarSize * 0.5f, star_fill, tokens);
    }
}

} // namespace XER::UI::Widgets
