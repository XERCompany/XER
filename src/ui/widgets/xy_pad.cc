#include "xy_pad.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr auto kDoubleClickWindow = std::chrono::milliseconds(450);
constexpr float kDoubleClickRadius = 12.0f;
// Shift during a drag = 4x slower (project knob convention).
constexpr float kShiftDragScale = 0.25f;
constexpr double kCommitIdleSeconds = 0.3;
constexpr float kPadding = 8.0f;
constexpr float kHandleRadius = 6.0f;
} // namespace

XyPad::XyPad() {
    SetFocusable(true);
}

std::shared_ptr<XyPad> XyPad::Create() {
    return std::shared_ptr<XyPad>(new XyPad());
}

void XyPad::SetValue(float x, float y) {
    x_ = std::clamp(x, 0.0f, 1.0f);
    y_ = std::clamp(y, 0.0f, 1.0f);
    Invalidate();
}

void XyPad::SetStep(float normalized_step) {
    step_ = std::max(0.0001f, normalized_step);
}
void XyPad::SetFineStep(float normalized_step) {
    fine_step_ = std::max(0.0001f, normalized_step);
}
void XyPad::SetLargeStep(float normalized_step) {
    large_step_ = std::max(0.0001f, normalized_step);
}

void XyPad::SetResetPoint(float x, float y) {
    reset_x_ = std::clamp(x, 0.0f, 1.0f);
    reset_y_ = std::clamp(y, 0.0f, 1.0f);
}
void XyPad::ClearResetPoint() {
    reset_x_.reset();
    reset_y_.reset();
}

void XyPad::SetShowGuides(bool show) {
    show_guides_ = show;
    Invalidate();
}
void XyPad::SetCaption(std::string caption) {
    caption_ = std::move(caption);
    Invalidate();
}
void XyPad::SetAxisLabels(std::string x_label, std::string y_label) {
    x_label_ = std::move(x_label);
    y_label_ = std::move(y_label);
    Invalidate();
}

void XyPad::SetOnValueChange(std::function<void(float, float)> callback) {
    on_value_change_ = std::move(callback);
}
void XyPad::SetOnValueCommitted(std::function<void(float, float)> callback) {
    on_value_committed_ = std::move(callback);
}

Layout::Size XyPad::GetMinSize() const {
    return {64.0f, 64.0f};
}
Layout::Size XyPad::GetPreferredSize() const {
    return {160.0f, 120.0f};
}
Layout::Size XyPad::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

void XyPad::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Rect XyPad::PadInner() const {
    return {bounds_.x + kPadding,
            bounds_.y + kPadding,
            std::max(1.0f, bounds_.width - 2.0f * kPadding),
            std::max(1.0f, bounds_.height - 2.0f * kPadding)};
}

Layout::Point XyPad::HandleCenter() const {
    const auto inner = PadInner();
    // Y axis inverted: normalized 1.0 at the top.
    return {inner.x + x_ * inner.width,
            inner.y + (1.0f - y_) * inner.height};
}

void XyPad::ApplyGesture(float x, float y) {
    const float nx = std::clamp(x, 0.0f, 1.0f);
    const float ny = std::clamp(y, 0.0f, 1.0f);
    if (nx == x_ && ny == y_) {
        return;
    }
    x_ = nx;
    y_ = ny;
    pending_commit_ = true;
    commit_idle_ = 0.0;
    if (on_value_change_) {
        on_value_change_(x_, y_);
    }
    Invalidate();
}

void XyPad::CommitGesture() {
    if (!pending_commit_) {
        return;
    }
    pending_commit_ = false;
    commit_idle_ = 0.0;
    if (on_value_committed_) {
        on_value_committed_(x_, y_);
    }
}

void XyPad::ResetValue() {
    if (!reset_x_.has_value() || !reset_y_.has_value()) {
        return;
    }
    x_ = *reset_x_;
    y_ = *reset_y_;
    pending_commit_ = true;
    commit_idle_ = 0.0;
    if (on_value_change_) {
        on_value_change_(x_, y_);
    }
    CommitGesture();
    Invalidate();
}

void XyPad::Tick(double dt_seconds) {
    hover_glow_.Update(static_cast<float>(dt_seconds));
    if (pending_commit_ && !dragging_) {
        commit_idle_ += dt_seconds;
        if (commit_idle_ >= kCommitIdleSeconds) {
            CommitGesture();
        }
    }
    if (IsFocused() != was_focused_) {
        was_focused_ = IsFocused();
        Invalidate();
    }
}

bool XyPad::HandleEvent(const Event& event) {
    if (!IsEnabled()) {
        return false;
    }

    if (event.type == Event::Type::Blur) {
        dragging_ = false;
        CommitGesture();
        return false;
    }

    switch (event.type) {
    case Event::Type::MouseDown:
        if (event.mouse_button != MouseButton::Left) {
            return false;
        }
        dragging_ = true;
        // Grab-relative dragging: the handle does not jump to the
        // pointer on press — the offset captured here is preserved
        // through the drag (the no-jump convention of the knob).
        grab_offset_ = {event.position.x - HandleCenter().x,
                        event.position.y - HandleCenter().y};
        return true;

    case Event::Type::MouseMove: {
        if (!dragging_ || event.mouse_button != MouseButton::Left) {
            hover_glow_.Set(1.0f, 0.12f);
            return false;
        }
        const auto inner = PadInner();
        const float fine = event.is_shift ? kShiftDragScale : 1.0f;
        // In fine mode the drag is relative to the CURRENT position
        // rather than absolute pointer tracking — same net effect with
        // scaled deltas for shift precision.
        const float px = event.position.x - grab_offset_.x;
        const float py = event.position.y - grab_offset_.y;
        float tx = (px - inner.x) / inner.width;
        float ty = 1.0f - (py - inner.y) / inner.height;
        if (event.is_shift) {
            // Blend toward the target by the fine factor — diagonal
            // shift-drags stay smooth instead of teleporting.
            tx = x_ + (tx - x_) * fine;
            ty = y_ + (ty - y_) * fine;
        }
        ApplyGesture(tx, ty);
        return true;
    }

    case Event::Type::MouseUp:
        if (event.mouse_button != MouseButton::Left || !dragging_) {
            return false;
        }
        dragging_ = false;
        CommitGesture();
        Invalidate();
        return true;

    case Event::Type::Click: {
        if (event.mouse_button != MouseButton::Left) {
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        const float dist = std::hypot(
            event.position.x - last_click_pos_.x,
            event.position.y - last_click_pos_.y);
        const bool double_click =
            now - last_click_ < kDoubleClickWindow &&
            dist <= kDoubleClickRadius;
        last_click_ = now;
        last_click_pos_ = event.position;
        if (double_click) {
            last_click_ = std::chrono::steady_clock::time_point{};
            ResetValue();
        }
        return true;
    }

    case Event::Type::MouseWheel:
        if (!IsFocused() || event.wheel_delta == 0) {
            return false;
        }
        {
            const float notch = static_cast<float>(event.wheel_delta) / 120.0f;
            if (event.is_shift) {
                ApplyGesture(x_, y_ + notch * step_);
            } else {
                ApplyGesture(x_ + notch * step_, y_);
            }
        }
        return true;

    case Event::Type::KeyDown: {
        if (!IsFocused()) {
            return false;
        }
        const float step = event.is_shift ? fine_step_ : step_;
        switch (event.key) {
        case KeyCode::ArrowLeft:  ApplyGesture(x_ - step, y_); return true;
        case KeyCode::ArrowRight: ApplyGesture(x_ + step, y_); return true;
        case KeyCode::ArrowUp:    ApplyGesture(x_, y_ + step); return true;
        case KeyCode::ArrowDown:  ApplyGesture(x_, y_ - step); return true;
        case KeyCode::PageUp:     ApplyGesture(x_, y_ + large_step_); return true;
        case KeyCode::PageDown:   ApplyGesture(x_, y_ - large_step_); return true;
        case KeyCode::Home:       ApplyGesture(0.0f, y_); return true;
        case KeyCode::End:        ApplyGesture(1.0f, y_); return true;
        case KeyCode::Delete:
        case KeyCode::Backspace:  ResetValue(); return true;
        default: return false;
        }
    }

    default:
        return false;
    }
}

void XyPad::Render(Rendering::Renderer& renderer,
                   const Theme::Tokens& tokens) {
    const bool enabled = IsEnabled();
    const auto inner = PadInner();
    if (inner.width <= 2.0f || inner.height <= 2.0f) {
        return;
    }

    const Theme::Color surface = enabled ? tokens.surface : tokens.background;
    const Theme::Color border = enabled ? tokens.border : tokens.muted;
    const Theme::Color accent = enabled ? tokens.accent : tokens.muted;

    // Pad surface and frame.
    renderer.FillRect(inner, surface, 4.0f);
    renderer.StrokeRect(inner, border, 1.0f, 4.0f);

    // Crosshair guides through the current value.
    const auto center = HandleCenter();
    if (show_guides_) {
        Theme::Color guide = tokens.muted;
        guide.a *= 0.5f;
        renderer.DrawLine({inner.x, center.y}, {inner.x + inner.width, center.y},
                          guide, 1.0f);
        renderer.DrawLine({center.x, inner.y}, {center.x, inner.y + inner.height},
                          guide, 1.0f);
    }

    // The trail quadrant: a subtle fill from the origin corner to the
    // handle gives the pad a sense of magnitude, like the lighting on
    // the KAOSS surface.
    Theme::Color fill = accent;
    fill.a *= 0.14f + 0.10f * hover_glow_.Value();
    renderer.FillRect({inner.x, center.y,
                       center.x - inner.x, inner.y + inner.height - center.y},
                      fill, 0.0f);

    // The handle dot with an accent ring; radius swells slightly on
    // hover and drag for tactile feedback.
    const float radius = kHandleRadius *
        (dragging_ ? 1.25f : 1.0f + 0.15f * hover_glow_.Value());
    renderer.FillRect({center.x - radius, center.y - radius,
                       radius * 2.0f, radius * 2.0f}, accent, radius);
    renderer.StrokeRect({center.x - radius - 2.0f, center.y - radius - 2.0f,
                         (radius + 2.0f) * 2.0f, (radius + 2.0f) * 2.0f},
                        border, 1.0f, radius + 2.0f);

    // Caption in the top-left corner, axis labels along the edges.
    Rendering::TextStyle caption_style;
    caption_style.size = 11.0f;
    caption_style.color = tokens.muted;
    if (!caption_.empty()) {
        renderer.DrawText(caption_, {inner.x + 4.0f, inner.y + 3.0f,
                                     inner.width - 8.0f, 14.0f}, caption_style);
    }
    if (!x_label_.empty()) {
        renderer.DrawText(x_label_, {inner.x + 4.0f,
                                     inner.y + inner.height - 17.0f,
                                     inner.width - 8.0f, 14.0f}, caption_style);
    }
    if (!y_label_.empty()) {
        renderer.DrawText(y_label_, {inner.x + inner.width - 60.0f,
                                     inner.y + 3.0f,
                                     56.0f, 14.0f}, caption_style);
    }

    // Focus ring — keyboard/programmatic focus only, per the project
    // focus-reason contract.
    if (IsFocusRingVisible()) {
        renderer.StrokeRect({inner.x - 2.0f, inner.y - 2.0f,
                             inner.width + 4.0f, inner.height + 4.0f},
                            tokens.ring, 1.5f, 6.0f);
    }
}

std::string XyPad::GetDebugText() const {
    return "XyPad x=" + std::to_string(x_) + " y=" + std::to_string(y_);
}

} // namespace XER::UI::Widgets
