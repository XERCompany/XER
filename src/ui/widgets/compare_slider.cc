#include "compare_slider.h"

#include <algorithm>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

CompareSlider::CompareSlider() {
    SetFocusable(true);
}

std::shared_ptr<CompareSlider> CompareSlider::Create() {
    return std::shared_ptr<CompareSlider>(new CompareSlider());
}

void CompareSlider::SetLayers(PaintCallback paint_left, PaintCallback paint_right) {
    paint_left_ = std::move(paint_left);
    paint_right_ = std::move(paint_right);
    Invalidate();
}

void CompareSlider::SetPosition(float position) {
    const float clamped = std::clamp(position, 0.0f, 1.0f);
    if (clamped == position_) return;
    position_ = clamped;
    Invalidate();
}

void CompareSlider::SetOnPositionChanged(std::function<void(float)> callback) {
    on_position_changed_ = std::move(callback);
}

void CompareSlider::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size CompareSlider::GetMinSize() const { return {80.0f, 60.0f}; }
Layout::Size CompareSlider::GetPreferredSize() const { return {480.0f, 320.0f}; }
Layout::Size CompareSlider::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void CompareSlider::Tick(double) {}

bool CompareSlider::HandleEvent(const Event& event) {
    const auto b = GetBounds();
    const float divider_x = b.x + position_ * b.width;

    switch (event.type) {
    case Event::Type::MouseDown: {
        // Grab tolerance wider than the 1px line — Fitts' law, the
        // divider is the only interactive element so the whole frame
        // may as well grab it (matching every before/after widget).
        if (!b.Contains(event.position)) return false;
        dragging_ = true;
        SetPosition((event.position.x - b.x) / b.width);
        if (on_position_changed_) on_position_changed_(position_);
        return true;
    }
    case Event::Type::MouseMove: {
        if (!dragging_) return false;
        SetPosition((event.position.x - b.x) / b.width);
        if (on_position_changed_) on_position_changed_(position_);
        return true;
    }
    case Event::Type::MouseUp: {
        if (dragging_) {
            dragging_ = false;
            return true;
        }
        return false;
    }
    case Event::Type::KeyDown: {
        // Fine comparison steps: arrows move 1/100th of the width,
        // shift coarsens to a tenth, Home/End pin the extremes — the
        // WAI-APG slider keyboard model.
        float step = 0.01f;
        if (event.is_shift) step = 0.1f;
        if (event.key == KeyCode::ArrowLeft) {
            SetPosition(position_ - step);
        } else if (event.key == KeyCode::ArrowRight) {
            SetPosition(position_ + step);
        } else if (event.key == KeyCode::Home) {
            SetPosition(0.0f);
        } else if (event.key == KeyCode::End) {
            SetPosition(1.0f);
        } else {
            return false;
        }
        if (on_position_changed_) on_position_changed_(position_);
        return true;
    }
    default:
        return false;
    }
}

void CompareSlider::Render(Rendering::Renderer& renderer,
                           const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;

    renderer.FillRect(b, tokens.background, tokens.radius_medium);

    const float divider_x = b.x + position_ * b.width;

    // Left layer clipped to the left of the divider, right layer to
    // the right — each paints the full frame but only its side shows.
    if (paint_left_ && divider_x > b.x) {
        renderer.PushClip({b.x, b.y, divider_x - b.x, b.height});
        paint_left_(renderer, b);
        renderer.PopClip();
    }
    if (paint_right_ && divider_x < b.x + b.width) {
        renderer.PushClip({divider_x, b.y, b.x + b.width - divider_x, b.height});
        paint_right_(renderer, b);
        renderer.PopClip();
    }

    // Divider line with the grab handle — a circle straddling the line
    // is the universal affordance across every implementation.
    renderer.DrawLine({divider_x, b.y}, {divider_x, b.y + b.height},
                      tokens.foreground, 2.0f);
    const float cy = b.y + b.height * 0.5f;
    constexpr float kHandleRadius = 12.0f;
    renderer.FillRect({divider_x - kHandleRadius, cy - kHandleRadius,
                       kHandleRadius * 2.0f, kHandleRadius * 2.0f},
                      tokens.surface, kHandleRadius);
    renderer.StrokeRect({divider_x - kHandleRadius, cy - kHandleRadius,
                         kHandleRadius * 2.0f, kHandleRadius * 2.0f},
                        tokens.foreground, 1.5f, kHandleRadius);
    // Chevrons inside the handle.
    renderer.DrawLine({divider_x - 5.0f, cy - 4.0f}, {divider_x - 2.0f, cy}, tokens.foreground, 1.5f);
    renderer.DrawLine({divider_x - 2.0f, cy}, {divider_x - 5.0f, cy + 4.0f}, tokens.foreground, 1.5f);
    renderer.DrawLine({divider_x + 5.0f, cy - 4.0f}, {divider_x + 2.0f, cy}, tokens.foreground, 1.5f);
    renderer.DrawLine({divider_x + 2.0f, cy}, {divider_x + 5.0f, cy + 4.0f}, tokens.foreground, 1.5f);

    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);
}

} // namespace XER::UI::Widgets
