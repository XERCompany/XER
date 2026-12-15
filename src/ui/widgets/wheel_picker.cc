#include "widgets/wheel_picker.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kRowHeight = 32.0f;
constexpr int kVisibleRows = 5;  // odd: one center, two either side
// Exponential settle time constants (hairline-ui measurements): a
// nudge settles fast, a fling coasts longer.
constexpr float kSettleTau = 0.28f;
// Rubber band: past-the-end drag stretches with diminishing returns.
constexpr float kRubberLimit = 1.5f;
} // namespace

WheelPicker::WheelPicker() {
    SetFocusable(true);
}

std::shared_ptr<WheelPicker> WheelPicker::Create() {
    return std::shared_ptr<WheelPicker>(new WheelPicker());
}

void WheelPicker::SetItems(std::vector<std::string> items) {
    items_ = std::move(items);
    selected_ = std::clamp(selected_, 0,
                           std::max(0, static_cast<int>(items_.size()) - 1));
    position_ = static_cast<float>(selected_);
    Invalidate();
}

void WheelPicker::SetSelectedIndex(int index) {
    if (items_.empty()) return;
    selected_ = std::clamp(index, 0, static_cast<int>(items_.size()) - 1);
    settling_ = true;
    settle_target_ = static_cast<float>(selected_);
    Invalidate();
}

void WheelPicker::SetOnSelect(std::function<void(int)> cb) {
    on_select_ = std::move(cb);
}

void WheelPicker::SetLooping(bool looping) {
    looping_ = looping;
}

void WheelPicker::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

float WheelPicker::ClampPosition(float pos) const {
    const float max_pos =
        std::max(0.0f, static_cast<float>(items_.size()) - 1.0f);
    return std::clamp(pos, 0.0f, max_pos);
}

void WheelPicker::SettleOntoNearest() {
    const float max_pos =
        std::max(0.0f, static_cast<float>(items_.size()) - 1.0f);
    float target = std::round(position_);
    if (looping_ && !items_.empty()) {
        const float n = static_cast<float>(items_.size());
        // Looping drums settle to the nearest row the short way round.
        while (target - position_ > n * 0.5f) target -= n;
        while (target - position_ < -n * 0.5f) target += n;
    } else {
        target = std::clamp(target, 0.0f, max_pos);
    }
    settling_ = true;
    settle_target_ = target;
}

void WheelPicker::CommitIfResting() {
    if (resting_committed_ || items_.empty()) return;
    resting_committed_ = true;
    int index = static_cast<int>(std::round(position_));
    if (looping_) {
        const int n = static_cast<int>(items_.size());
        index = ((index % n) + n) % n;
    } else {
        index = std::clamp(index, 0, static_cast<int>(items_.size()) - 1);
    }
    if (index != selected_) {
        selected_ = index;
        if (on_select_) on_select_(selected_);
    }
}

bool WheelPicker::HandleEvent(const Event& event) {
    if (!IsEnabled() || items_.empty()) return false;
    const auto b = GetBounds();
    const float center_y = b.y + b.height * 0.5f;

    switch (event.type) {
        case Event::Type::MouseDown:
            if (event.mouse_button == MouseButton::Left &&
                b.Contains(event.position)) {
                dragging_ = true;
                settling_ = false;
                velocity_ = 0.0f;
                drag_grab_pos_ = position_;
                drag_grab_y_ = event.position.y;
                drag_samples_.clear();
                drag_samples_.emplace_back(
                    std::chrono::steady_clock::now(), position_);
                resting_committed_ = false;
                return true;
            }
            return false;
        case Event::Type::MouseMove:
            if (dragging_) {
                const float dy = event.position.y - drag_grab_y_;
                float pos = drag_grab_pos_ - dy / kRowHeight;
                if (!looping_) {
                    // Rubber band past the ends: displacement shrinks
                    // with distance, capped at kRubberLimit rows.
                    const float max_pos = static_cast<float>(items_.size()) - 1.0f;
                    if (pos < 0.0f) {
                        pos = -kRubberLimit *
                              (1.0f - 1.0f / (std::fabs(pos) / kRubberLimit + 1.0f));
                    } else if (pos > max_pos) {
                        const float over = pos - max_pos;
                        pos = max_pos + kRubberLimit *
                              (1.0f - 1.0f / (over / kRubberLimit + 1.0f));
                    }
                }
                position_ = pos;
                const auto now = std::chrono::steady_clock::now();
                drag_samples_.emplace_back(now, pos);
                while (drag_samples_.size() > 2 &&
                       now - drag_samples_.front().first >
                           std::chrono::milliseconds(90)) {
                    drag_samples_.erase(drag_samples_.begin());
                }
                Invalidate();
                return true;
            }
            return false;
        case Event::Type::MouseUp:
            if (dragging_ && event.mouse_button == MouseButton::Left) {
                dragging_ = false;
                // Release velocity from the last 90ms of movement,
                // projected forward, decides the landing row.
                velocity_ = 0.0f;
                if (drag_samples_.size() >= 2) {
                    const auto& first = drag_samples_.front();
                    const auto& last = drag_samples_.back();
                    const float dt = std::chrono::duration<float>(
                        last.first - first.first).count();
                    if (dt > 0.001f) {
                        velocity_ = (last.second - first.second) / dt;
                    }
                }
                if (std::fabs(velocity_) < 0.15f) {
                    // Slow release: settle on the nearest row.
                    SettleOntoNearest();
                } else {
                    // Fling: project the velocity forward with decay.
                    position_ += velocity_ * 0.18f;
                    if (!looping_) position_ = ClampPosition(position_);
                    SettleOntoNearest();
                }
                Invalidate();
                return true;
            }
            return false;
        case Event::Type::MouseWheel:
            if (b.Contains(event.position)) {
                dragging_ = false;
                resting_committed_ = false;
                settling_ = false;
                position_ -= static_cast<float>(event.wheel_delta) / 120.0f;
                if (!looping_) position_ = ClampPosition(position_);
                SettleOntoNearest();
                Invalidate();
                return true;
            }
            return false;
        case Event::Type::KeyDown: {
            int step = 0;
            if (event.key == KeyCode::ArrowUp) step = -1;
            else if (event.key == KeyCode::ArrowDown) step = 1;
            else if (event.key == KeyCode::PageUp) step = -5;
            else if (event.key == KeyCode::PageDown) step = 5;
            else if (event.key == KeyCode::Home) {
                position_ = 0.0f;
                settling_ = true;
                settle_target_ = 0.0f;
                resting_committed_ = false;
                Invalidate();
                return true;
            } else if (event.key == KeyCode::End) {
                settle_target_ =
                    std::max(0.0f, static_cast<float>(items_.size()) - 1.0f);
                settling_ = true;
                resting_committed_ = false;
                Invalidate();
                return true;
            } else {
                return false;
            }
            if (step != 0) {
                float target = std::round(position_) + static_cast<float>(step);
                if (looping_ && !items_.empty()) {
                    const float n = static_cast<float>(items_.size());
                    while (target - position_ > n * 0.5f) target -= n;
                    while (target - position_ < -n * 0.5f) target += n;
                } else {
                    target = ClampPosition(target);
                }
                settling_ = true;
                settle_target_ = target;
                resting_committed_ = false;
                Invalidate();
                return true;
            }
            return false;
        }
        default:
            return false;
    }
    (void)center_y;
}

void WheelPicker::Tick(double dt_seconds) {
    if (!settling_) return;
    const float dt = static_cast<float>(dt_seconds);
    // Exponential approach: position decays toward the target row with
    // the drum time constant; snapping when close enough keeps the
    // wheel from creeping forever.
    const float diff = settle_target_ - position_;
    const float step = diff * (1.0f - std::exp(-dt / kSettleTau));
    position_ += step;
    if (std::fabs(diff) < 0.002f) {
        position_ = settle_target_;
        settling_ = false;
        CommitIfResting();
    }
    Invalidate();
}

void WheelPicker::Render(Rendering::Renderer& renderer,
                         const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || items_.empty()) return;

    const float center_y = b.y + b.height * 0.5f;
    const int n = static_cast<int>(items_.size());

    // Center band: the selection lens.
    const Layout::Rect band{b.x + 4.0f, center_y - kRowHeight * 0.5f,
                            b.width - 8.0f, kRowHeight};
    renderer.FillRect(band, tokens.secondary, tokens.radius_small);
    renderer.DrawLine({band.x + 6.0f, band.y},
                      {band.Right() - 6.0f, band.y}, tokens.border, 1.0f);
    renderer.DrawLine({band.x + 6.0f, band.Bottom()},
                      {band.Right() - 6.0f, band.Bottom()}, tokens.border,
                      1.0f);

    renderer.PushClip(b);
    const int range = kVisibleRows / 2 + 1;
    for (int offset = -range; offset <= range; ++offset) {
        const float virtual_row = position_ + static_cast<float>(offset);
        int index = static_cast<int>(std::round(virtual_row));
        if (looping_) {
            index = ((index % n) + n) % n;
        } else if (index < 0 || index >= n) {
            continue;
        }
        // Row placement: fractional distance from center drives both
        // position and the cylinder fade.
        const float frac = virtual_row - position_;
        const float row_center = center_y + frac * kRowHeight;
        // Cylinder approximation: rows compress and fade toward the
        // rim as they leave the center — cos falloff like the drum.
        const float angle = frac / static_cast<float>(kVisibleRows) * 1.9f;
        const float cos_falloff = std::cos(angle);
        if (cos_falloff <= 0.02f) continue;

        Rendering::TextStyle style;
        style.size = 14.0f * (0.85f + 0.15f * cos_falloff);
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
        const bool is_center = std::fabs(virtual_row - position_) < 0.5f &&
                               std::fabs(position_ - std::round(position_)) < 0.5f &&
                               index == static_cast<int>(std::round(position_)) % n;
        style.weight = is_center ? 600 : 400;
        Theme::Color color = is_center ? tokens.foreground : tokens.muted;
        color.a *= cos_falloff;
        style.color = color;

        const float text_h =
            renderer.MeasureText(items_[index], style).height;
        const float text_w =
            renderer.MeasureText(items_[index], style).width;
        renderer.DrawText(
            items_[index],
            Layout::Rect{b.x + (b.width - text_w) * 0.5f,
                         row_center - text_h * 0.5f, text_w + 1.0f,
                         text_h + 1.0f},
            style);
    }
    renderer.PopClip();

    if (IsFocusRingVisible()) {
        renderer.StrokeRect(b, tokens.ring, 1.5f, tokens.radius_medium);
    }
}

Layout::Size WheelPicker::GetMinSize() const {
    return {80.0f, kRowHeight * 3.0f};
}

Layout::Size WheelPicker::GetPreferredSize() const {
    return {140.0f, kRowHeight * static_cast<float>(kVisibleRows)};
}

Layout::Size WheelPicker::GetMaxSize() const {
    return {300.0f, kRowHeight * static_cast<float>(kVisibleRows)};
}

} // namespace XER::UI::Widgets
