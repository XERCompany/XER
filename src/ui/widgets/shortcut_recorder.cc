#include "widgets/shortcut_recorder.h"

#include <algorithm>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kHeight = 30.0f;
constexpr float kPadX = 10.0f;

std::string KeyName(KeyCode key) {
    if (key >= KeyCode::A && key <= KeyCode::Z) {
        const int idx = static_cast<int>(key) - static_cast<int>(KeyCode::A);
        return std::string(1, static_cast<char>('A' + idx));
    }
    if (key >= KeyCode::D0 && key <= KeyCode::D9) {
        const int idx = static_cast<int>(key) - static_cast<int>(KeyCode::D0);
        return std::string(1, static_cast<char>('0' + idx));
    }
    switch (key) {
        case KeyCode::Tab: return "Tab";
        case KeyCode::Enter: return "Enter";
        case KeyCode::Space: return "Space";
        case KeyCode::Backspace: return "Backspace";
        case KeyCode::Delete: return "Delete";
        case KeyCode::ArrowLeft: return "Left";
        case KeyCode::ArrowRight: return "Right";
        case KeyCode::ArrowUp: return "Up";
        case KeyCode::ArrowDown: return "Down";
        case KeyCode::Home: return "Home";
        case KeyCode::End: return "End";
        case KeyCode::PageUp: return "PageUp";
        case KeyCode::PageDown: return "PageDown";
        case KeyCode::F5: return "F5";
        case KeyCode::Slash: return "/";
        default: return {};
    }
}
} // namespace

ShortcutRecorder::ShortcutRecorder() {
    SetFocusable(true);
}

std::shared_ptr<ShortcutRecorder> ShortcutRecorder::Create() {
    return std::shared_ptr<ShortcutRecorder>(new ShortcutRecorder());
}

void ShortcutRecorder::SetShortcut(std::string shortcut) {
    shortcut_ = std::move(shortcut);
    conflict_ = std::find(forbidden_.begin(), forbidden_.end(), shortcut_) !=
                forbidden_.end();
    Invalidate();
}

void ShortcutRecorder::SetPlaceholder(std::string placeholder) {
    placeholder_ = std::move(placeholder);
    Invalidate();
}

void ShortcutRecorder::SetForbidden(std::vector<std::string> chords) {
    forbidden_ = std::move(chords);
    conflict_ = !shortcut_.empty() &&
                std::find(forbidden_.begin(), forbidden_.end(), shortcut_) !=
                    forbidden_.end();
    Invalidate();
}

void ShortcutRecorder::SetOnChange(std::function<void(const std::string&)> cb) {
    on_change_ = std::move(cb);
}

void ShortcutRecorder::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool ShortcutRecorder::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;

    if (event.type == Event::Type::Click) {
        if (GetBounds().Contains(event.position)) {
            recording_ = true;
            Invalidate();
            return true;
        }
        if (recording_) {
            recording_ = false;
            Invalidate();
        }
        return false;
    }

    if (event.type == Event::Type::KeyDown && recording_) {
        // Escape cancels the recording — it never records, per the
        // recorder consensus. Backspace/Delete clear the stored chord.
        if (event.key == KeyCode::Escape && !event.is_ctrl &&
            !event.is_shift && !event.is_alt) {
            recording_ = false;
            Invalidate();
            return true;
        }
        if ((event.key == KeyCode::Backspace || event.key == KeyCode::Delete) &&
            !event.is_ctrl && !event.is_shift && !event.is_alt) {
            shortcut_.clear();
            conflict_ = false;
            recording_ = false;
            if (on_change_) on_change_(shortcut_);
            Invalidate();
            return true;
        }
        const std::string key_name = KeyName(event.key);
        if (key_name.empty()) return true;  // swallow while recording

        std::string chord;
        if (event.is_ctrl) chord += "Ctrl+";
        if (event.is_alt) chord += "Alt+";
        if (event.is_shift) chord += "Shift+";
        chord += key_name;

        shortcut_ = chord;
        conflict_ = std::find(forbidden_.begin(), forbidden_.end(), chord) !=
                    forbidden_.end();
        recording_ = false;
        // Conflicting chords still commit — the user sees the red and
        // decides; silently rejecting feels like broken input.
        if (on_change_) on_change_(shortcut_);
        Invalidate();
        return true;
    }
    // While recording, eat everything so the chord doesn't trigger the
    // app command it names.
    if (recording_) return true;
    return false;
}

void ShortcutRecorder::Render(Rendering::Renderer& renderer,
                              const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    renderer.FillRect(b, recording_ ? tokens.secondary : tokens.input,
                      tokens.radius_small);
    const Theme::Color border =
        conflict_ ? tokens.danger : recording_ ? tokens.accent : tokens.border;
    renderer.StrokeRect(b, border, recording_ || conflict_ ? 1.5f : 1.0f,
                        tokens.radius_small);

    Rendering::TextStyle style;
    style.size = 12.0f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
    const Layout::Rect text_rect{b.x + kPadX, b.y, b.width - 2.0f * kPadX,
                                 b.height};

    if (recording_) {
        style.color = tokens.accent;
        renderer.DrawText("Press shortcut…", text_rect, style);
    } else if (shortcut_.empty()) {
        style.color = tokens.muted;
        renderer.DrawText(placeholder_, text_rect, style);
    } else {
        style.color = conflict_ ? tokens.danger : tokens.foreground;
        style.weight = 500;
        renderer.DrawText(shortcut_, text_rect, style);
        if (conflict_) {
            Rendering::TextStyle warn;
            warn.size = 10.0f;
            warn.color = tokens.danger;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &warn);
            const float ww = renderer.MeasureText("in use", warn).width;
            renderer.DrawText("in use",
                              {b.Right() - ww - kPadX, b.y + 8.0f, ww + 1.0f,
                               b.height - 10.0f},
                              warn);
        }
    }
}

Layout::Size ShortcutRecorder::GetMinSize() const {
    return {120.0f, kHeight};
}

Layout::Size ShortcutRecorder::GetPreferredSize() const {
    return {200.0f, kHeight};
}

Layout::Size ShortcutRecorder::GetMaxSize() const {
    return {100000.0f, kHeight};
}

} // namespace XER::UI::Widgets
