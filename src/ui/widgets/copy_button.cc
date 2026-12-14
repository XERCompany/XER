#include "copy_button.h"

#include <algorithm>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr double kFeedbackSeconds = 1.5;
}

CopyButton::CopyButton() {
    SetFocusable(true);
}

std::shared_ptr<CopyButton> CopyButton::Create() {
    return std::shared_ptr<CopyButton>(new CopyButton());
}

void CopyButton::SetOnCopy(std::function<void(const std::string&)> callback) {
    on_copy_ = std::move(callback);
}

void CopyButton::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size CopyButton::GetMinSize() const { return {24.0f, 24.0f}; }
Layout::Size CopyButton::GetPreferredSize() const { return {28.0f, 28.0f}; }
Layout::Size CopyButton::GetMaxSize() const { return {48.0f, 48.0f}; }

void CopyButton::Tick(double dt_seconds) {
    if (copied_clock_ < 0.0) return;
    copied_clock_ += dt_seconds;
    if (copied_clock_ > kFeedbackSeconds) {
        copied_clock_ = -1.0;
    }
    Invalidate();
}

bool CopyButton::HandleEvent(const Event& event) {
    const bool activate =
        (event.type == Event::Type::Click && GetBounds().Contains(event.position)) ||
        (event.type == Event::Type::KeyDown &&
         (event.key == KeyCode::Space || event.key == KeyCode::Enter));
    if (!activate) return false;
    if (on_copy_) on_copy_(copy_text_);
    copied_clock_ = 0.0;
    Invalidate();
    return true;
}

void CopyButton::Render(Rendering::Renderer& renderer,
                        const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    // Ghost button: borderless until hovered, like every copy glyph in
    // docs and dashboards.
    if (IsHovered()) {
        renderer.FillRect(b, tokens.hover, tokens.radius_small);
    }

    const float cx = b.x + b.width * 0.5f;
    const float cy = b.y + b.height * 0.5f;
    const float s = std::min(b.width, b.height);

    if (copied_clock_ >= 0.0) {
        // Check glyph, success green.
        Theme::Color ok{0.25f, 0.75f, 0.35f, 1.0f};
        renderer.DrawLine({cx - s * 0.22f, cy}, {cx - s * 0.05f, cy + s * 0.18f}, ok, 1.8f);
        renderer.DrawLine({cx - s * 0.05f, cy + s * 0.18f}, {cx + s * 0.25f, cy - s * 0.2f}, ok, 1.8f);
    } else {
        // Overlapping-rectangles copy glyph.
        const Theme::Color glyph = tokens.muted;
        const float w = s * 0.4f, h = s * 0.48f;
        // Back sheet.
        renderer.StrokeRect({cx - w * 0.5f + 2.0f, cy - h * 0.5f - 1.0f, w, h}, glyph, 1.2f, 1.5f);
        // Front sheet (fill masks the back sheet's edge).
        renderer.FillRect({cx - w * 0.5f - 1.0f, cy - h * 0.5f + 2.0f, w, h},
                          tokens.surface, 1.5f);
        renderer.StrokeRect({cx - w * 0.5f - 1.0f, cy - h * 0.5f + 2.0f, w, h},
                            glyph, 1.2f, 1.5f);
    }
}

} // namespace XER::UI::Widgets
