#include "transport_bar.h"

#include <algorithm>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kButtonSize = 28.0f;
constexpr float kButtonGap = 4.0f;
constexpr float kPositionWidth = 92.0f;
} // namespace

TransportBar::TransportBar() {
    SetFocusable(true);
}

std::shared_ptr<TransportBar> TransportBar::Create() {
    return std::shared_ptr<TransportBar>(new TransportBar());
}

void TransportBar::SetPlaying(bool playing) {
    if (playing != playing_) { playing_ = playing; Invalidate(); }
}
void TransportBar::SetRecording(bool recording) {
    if (recording != recording_) { recording_ = recording; Invalidate(); }
}
void TransportBar::SetLooping(bool looping) {
    if (looping != looping_) { looping_ = looping; Invalidate(); }
}
void TransportBar::SetPositionText(std::string text) {
    if (text != position_text_) { position_text_ = std::move(text); Invalidate(); }
}

void TransportBar::SetOnPlay(std::function<void()> cb) { on_play_ = std::move(cb); }
void TransportBar::SetOnStop(std::function<void()> cb) { on_stop_ = std::move(cb); }
void TransportBar::SetOnRewind(std::function<void()> cb) { on_rewind_ = std::move(cb); }
void TransportBar::SetOnRecord(std::function<void()> cb) { on_record_ = std::move(cb); }
void TransportBar::SetOnLoop(std::function<void()> cb) { on_loop_ = std::move(cb); }

void TransportBar::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size TransportBar::GetMinSize() const { return {220.0f, 32.0f}; }
Layout::Size TransportBar::GetPreferredSize() const { return {280.0f, 36.0f}; }
Layout::Size TransportBar::GetMaxSize() const { return {480.0f, 56.0f}; }

Layout::Rect TransportBar::ButtonRect(Button which) const {
    const float x0 = bounds_.x + 6.0f;
    const float y = bounds_.y + (bounds_.height - kButtonSize) * 0.5f;
    const int idx = static_cast<int>(which);
    return {x0 + idx * (kButtonSize + kButtonGap), y, kButtonSize, kButtonSize};
}

void TransportBar::Press(Button which) {
    switch (which) {
    case Button::Rewind: if (on_rewind_) on_rewind_(); break;
    case Button::Play: if (on_play_) on_play_(); break;
    case Button::Stop: if (on_stop_) on_stop_(); break;
    case Button::Record: if (on_record_) on_record_(); break;
    case Button::Loop: if (on_loop_) on_loop_(); break;
    }
}

void TransportBar::Tick(double) {}

bool TransportBar::HandleEvent(const Event& event) {
    if (!IsEnabled()) {
        return false;
    }
    if (event.type == Event::Type::Click && event.mouse_button == MouseButton::Left) {
        for (const auto b : {Button::Rewind, Button::Play, Button::Stop,
                             Button::Record, Button::Loop}) {
            if (ButtonRect(b).Contains(event.position)) {
                Press(b);
                return true;
            }
        }
        return true;
    }
    // Space toggles play — the universal transport key, wired when the
    // bar itself holds focus.
    if (event.type == Event::Type::KeyDown && event.key == KeyCode::Space) {
        Press(Button::Play);
        return true;
    }
    return false;
}

void TransportBar::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    if (bounds_.width < 60.0f) {
        return;
    }
    const bool enabled = IsEnabled();
    const Theme::Color fg = enabled ? tokens.foreground : tokens.disabled;

    auto draw_button = [&](Button which, bool active, Theme::Color active_color) {
        const auto r = ButtonRect(which);
        renderer.FillRect(r, active ? active_color : tokens.surface, 4.0f);
        renderer.StrokeRect(r, tokens.border, 1.0f, 4.0f);
        const Theme::Color glyph = active ? tokens.accent_foreground : fg;
        const float cx = r.x + r.width * 0.5f;
        const float cy = r.y + r.height * 0.5f;
        const float s = r.width * 0.28f;
        switch (which) {
        case Button::Rewind:
            renderer.DrawLine({cx - s, cy - s}, {cx - s, cy + s}, glyph, 2.0f);
            renderer.DrawLine({cx + s, cy - s}, {cx - s * 0.4f, cy}, glyph, 2.0f);
            renderer.DrawLine({cx - s * 0.4f, cy}, {cx + s, cy + s}, glyph, 2.0f);
            break;
        case Button::Play:
            if (playing_) {
                renderer.DrawLine({cx - s * 0.5f, cy - s}, {cx - s * 0.5f, cy + s}, glyph, 2.4f);
                renderer.DrawLine({cx + s * 0.5f, cy - s}, {cx + s * 0.5f, cy + s}, glyph, 2.4f);
            } else {
                renderer.DrawLine({cx - s * 0.6f, cy - s}, {cx + s, cy}, glyph, 2.0f);
                renderer.DrawLine({cx + s, cy}, {cx - s * 0.6f, cy + s}, glyph, 2.0f);
                renderer.DrawLine({cx - s * 0.6f, cy + s}, {cx - s * 0.6f, cy - s}, glyph, 2.0f);
            }
            break;
        case Button::Stop:
            renderer.FillRect({cx - s * 0.8f, cy - s * 0.8f, s * 1.6f, s * 1.6f},
                              glyph, 1.0f);
            break;
        case Button::Record:
            renderer.FillRect({cx - s * 0.8f, cy - s * 0.8f, s * 1.6f, s * 1.6f},
                              glyph, s * 0.8f);
            break;
        case Button::Loop:
            renderer.DrawLine({cx - s, cy}, {cx - s, cy - s * 0.7f}, glyph, 1.8f);
            renderer.DrawLine({cx - s, cy - s * 0.7f}, {cx + s * 0.7f, cy - s * 0.7f}, glyph, 1.8f);
            renderer.DrawLine({cx + s * 0.7f, cy - s * 0.7f}, {cx + s, cy}, glyph, 1.8f);
            renderer.DrawLine({cx + s, cy}, {cx + s, cy + s * 0.7f}, glyph, 1.8f);
            renderer.DrawLine({cx + s, cy + s * 0.7f}, {cx - s * 0.7f, cy + s * 0.7f}, glyph, 1.8f);
            renderer.DrawLine({cx - s * 0.7f, cy + s * 0.7f}, {cx - s, cy}, glyph, 1.8f);
            break;
        }
    };

    // Record red, play/loop accent — the hardware color language.
    Theme::Color record_red{0.9f, 0.15f, 0.15f, 1.0f};
    draw_button(Button::Rewind, false, tokens.accent);
    draw_button(Button::Play, playing_, tokens.accent);
    draw_button(Button::Stop, false, tokens.accent);
    draw_button(Button::Record, recording_, record_red);
    draw_button(Button::Loop, looping_, tokens.accent);

    // Position readout — monospace-style right block.
    Rendering::TextStyle pos_style;
    pos_style.size = 13.0f;
    pos_style.color = fg;
    pos_style.weight = 500;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &pos_style);
    const float px = bounds_.x + 6.0f + kButtonSize * 5 + kButtonGap * 4 + 8.0f;
    const Layout::Rect pos_rect{px, bounds_.y, kPositionWidth, bounds_.height};
    renderer.FillRect(pos_rect, tokens.input, 4.0f);
    const auto measured = renderer.MeasureText(position_text_, pos_style);
    renderer.DrawText(position_text_,
                      {pos_rect.x + 8.0f,
                       pos_rect.y + std::max(0.0f, (pos_rect.height - measured.height) * 0.5f),
                       pos_rect.width - 16.0f, measured.height + 1.0f},
                      pos_style);

    if (IsFocusRingVisible()) {
        renderer.StrokeRect({bounds_.x - 1.0f, bounds_.y - 1.0f,
                             bounds_.width + 2.0f, bounds_.height + 2.0f},
                            tokens.ring, 1.5f, 4.0f);
    }
}

std::string TransportBar::GetDebugText() const {
    return std::string("TransportBar ") + (playing_ ? "playing" : "stopped");
}

} // namespace XER::UI::Widgets
