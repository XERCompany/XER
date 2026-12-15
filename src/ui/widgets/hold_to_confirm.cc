#include "hold_to_confirm.h"

#include <algorithm>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

HoldToConfirm::HoldToConfirm() {
    SetFocusable(true);
}

std::shared_ptr<HoldToConfirm> HoldToConfirm::Create() {
    return std::shared_ptr<HoldToConfirm>(new HoldToConfirm());
}

void HoldToConfirm::SetLabel(std::string label) {
    label_ = std::move(label);
    Invalidate();
}

void HoldToConfirm::SetOnConfirm(std::function<void()> callback) {
    on_confirm_ = std::move(callback);
}

void HoldToConfirm::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size HoldToConfirm::GetMinSize() const { return {120.0f, 32.0f}; }
Layout::Size HoldToConfirm::GetPreferredSize() const { return {180.0f, 36.0f}; }
Layout::Size HoldToConfirm::GetMaxSize() const { return {100000.0f, 48.0f}; }

void HoldToConfirm::Tick(double dt_seconds) {
    if (!holding_ || fired_) return;
    const double before = held_;
    held_ += dt_seconds;
    if (held_ >= hold_seconds_) {
        fired_ = true;
        holding_ = false;
        Invalidate();
        if (on_confirm_) on_confirm_();
        return;
    }
    // Progress repaint throttled to visible quanta.
    const auto b = GetBounds();
    if (static_cast<int>(before / hold_seconds_ * b.width) !=
        static_cast<int>(held_ / hold_seconds_ * b.width)) {
        Invalidate();
    }
}

bool HoldToConfirm::HandleEvent(const Event& event) {
    switch (event.type) {
    case Event::Type::MouseDown: {
        if (!GetBounds().Contains(event.position)) return false;
        holding_ = true;
        fired_ = false;
        held_ = 0.0;
        Invalidate();
        return true;
    }
    case Event::Type::MouseUp: {
        if (holding_) {
            // Released early: cancel. The fill drains back rather than
            // snapping, so the cancellation reads as deliberate.
            holding_ = false;
            held_ = 0.0;
            Invalidate();
            return true;
        }
        return false;
    }
    case Event::Type::KeyDown: {
        // Keyboard parity: holding Space or Enter confirms through the
        // same timer — a single tap must never fire a destructive action.
        if (event.key == KeyCode::Space || event.key == KeyCode::Enter) {
            if (!holding_) {
                holding_ = true;
                fired_ = false;
                held_ = 0.0;
                Invalidate();
            }
            return true;
        }
        return false;
    }
    case Event::Type::KeyUp: {
        if ((event.key == KeyCode::Space || event.key == KeyCode::Enter) && holding_) {
            holding_ = false;
            held_ = 0.0;
            Invalidate();
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

void HoldToConfirm::Render(Rendering::Renderer& renderer,
                           const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;

    // Destructive styling: the button announces its danger before the
    // interaction even starts.
    Theme::Color base{0.55f, 0.12f, 0.12f, 1.0f};
    Theme::Color fill{0.85f, 0.2f, 0.15f, 1.0f};
    renderer.FillRect(b, base, tokens.radius_medium);

    const double progress = std::clamp(held_ / hold_seconds_, 0.0, 1.0);
    if (progress > 0.0) {
        renderer.PushClip(b);
        renderer.FillRect({b.x, b.y, b.width * static_cast<float>(progress), b.height},
                          fill, tokens.radius_medium);
        renderer.PopClip();
    }
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);

    Rendering::TextStyle style;
    style.size = 12.0f;
    style.weight = 500;
    style.color = {1.0f, 1.0f, 1.0f, 1.0f};
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
    const auto measured = renderer.MeasureText(label_, style);
    const float tx = b.x + std::max(4.0f, (b.width - measured.width) * 0.5f);
    const float ty = b.y + (b.height - measured.height) * 0.5f;
    renderer.DrawText(label_, {tx, ty, measured.width + 2.0f, measured.height + 2.0f}, style);
}

} // namespace XER::UI::Widgets
