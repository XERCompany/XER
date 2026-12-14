#include "piano_keyboard.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

PianoKeyboard::PianoKeyboard() {
    SetFocusable(true);
}

std::shared_ptr<PianoKeyboard> PianoKeyboard::Create() {
    return std::shared_ptr<PianoKeyboard>(new PianoKeyboard());
}

bool PianoKeyboard::IsBlack(int note) {
    switch (note % 12) {
    case 1: case 3: case 6: case 8: case 10:
        return true;
    default:
        return false;
    }
}

void PianoKeyboard::SetRange(int lowest_note, int highest_note) {
    lowest_note = std::clamp(lowest_note, 0, 127);
    highest_note = std::clamp(highest_note, lowest_note + 11, 127);
    lowest_note_ = lowest_note;
    highest_note_ = highest_note;
    Invalidate();
}

void PianoKeyboard::SetOnNoteOn(std::function<void(int, float)> callback) {
    on_note_on_ = std::move(callback);
}
void PianoKeyboard::SetOnNoteOff(std::function<void(int)> callback) {
    on_note_off_ = std::move(callback);
}

void PianoKeyboard::SetNoteActive(int note, bool active) {
    if (note < 0 || note > 127) return;
    active_notes_[note] = active;
    Invalidate();
}

void PianoKeyboard::ClearActiveNotes() {
    std::fill(std::begin(active_notes_), std::end(active_notes_), false);
    Invalidate();
}

void PianoKeyboard::SetBaseOctave(int octave) {
    base_octave_ = std::clamp(octave, 0, 8);
}

void PianoKeyboard::NoteOn(int note, float velocity) {
    if (note < 0 || note > 127 || pressed_notes_[note]) return;
    pressed_notes_[note] = true;
    if (on_note_on_) {
        on_note_on_(note, std::clamp(velocity, 0.0f, 1.0f));
    }
    Invalidate();
}

void PianoKeyboard::NoteOff(int note) {
    if (note < 0 || note > 127 || !pressed_notes_[note]) return;
    pressed_notes_[note] = false;
    if (on_note_off_) {
        on_note_off_(note);
    }
    Invalidate();
}

int PianoKeyboard::NoteAt(const Layout::Point& pos) const {
    if (!bounds_.Contains(pos)) {
        return -1;
    }
    // Count white keys in range for the layout unit.
    int white_count = 0;
    for (int n = lowest_note_; n <= highest_note_; ++n) {
        if (!IsBlack(n)) ++white_count;
    }
    if (white_count == 0) return -1;
    const float white_w = bounds_.width / white_count;
    const float black_h = bounds_.height * 0.6f;
    const float black_w = white_w * 0.65f;

    // Black keys sit above whites in hit priority — test them first
    // within their shallow height band.
    float x = bounds_.x;
    int white_index = 0;
    for (int n = lowest_note_; n <= highest_note_; ++n) {
        if (IsBlack(n)) {
            const float bx = bounds_.x + white_index * white_w - black_w * 0.5f;
            if (pos.x >= bx && pos.x <= bx + black_w &&
                pos.y <= bounds_.y + black_h) {
                return n;
            }
        } else {
            ++white_index;
        }
    }
    (void)x;
    // White keys.
    white_index = 0;
    for (int n = lowest_note_; n <= highest_note_; ++n) {
        if (IsBlack(n)) continue;
        const float wx = bounds_.x + white_index * white_w;
        if (pos.x >= wx && pos.x <= wx + white_w) {
            return n;
        }
        ++white_index;
    }
    return -1;
}

void PianoKeyboard::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size PianoKeyboard::GetMinSize() const { return {120.0f, 40.0f}; }
Layout::Size PianoKeyboard::GetPreferredSize() const { return {360.0f, 72.0f}; }
Layout::Size PianoKeyboard::GetMaxSize() const { return {100000.0f, 160.0f}; }

void PianoKeyboard::Tick(double) {}

bool PianoKeyboard::HandleEvent(const Event& event) {
    if (!IsEnabled()) {
        return false;
    }

    if (event.type == Event::Type::Blur) {
        if (mouse_note_ >= 0) {
            NoteOff(mouse_note_);
            mouse_note_ = -1;
        }
        return false;
    }

    switch (event.type) {
    case Event::Type::MouseDown: {
        if (event.mouse_button != MouseButton::Left) return false;
        const int note = NoteAt(event.position);
        if (note < 0) return false;
        mouse_note_ = note;
        // Velocity from vertical press position: pressing near the
        // bottom edge of the key is a harder strike — the standard
        // software-keyboard gesture.
        const float depth = (event.position.y - bounds_.y) /
            std::max(1.0f, bounds_.height);
        NoteOn(note, 0.3f + 0.7f * depth);
        return true;
    }

    case Event::Type::MouseMove: {
        if (mouse_note_ < 0 || event.mouse_button != MouseButton::Left) return false;
        const int note = NoteAt(event.position);
        if (note >= 0 && note != mouse_note_) {
            // Gliding across keys with the button held — legato slide,
            // each key releasing as the next strikes.
            NoteOff(mouse_note_);
            mouse_note_ = note;
            const float depth = (event.position.y - bounds_.y) /
                std::max(1.0f, bounds_.height);
            NoteOn(note, 0.3f + 0.7f * depth);
        }
        return true;
    }

    case Event::Type::MouseUp: {
        if (event.mouse_button != MouseButton::Left) return false;
        if (mouse_note_ >= 0) {
            NoteOff(mouse_note_);
            mouse_note_ = -1;
            return true;
        }
        return false;
    }

    case Event::Type::KeyDown: {
        // Tracker-style typing rows: ZSXDCVGBHNJM white, AWSEDFTGYHUJ
        // black-ish rows (the classic two-row piano layout), digit
        // row shifts the octave. Letter key delivery depends on the
        // host routing non-chord keys to the focused widget.
        static const struct { KeyCode key; int semitone; } kRows[] = {
            {KeyCode::Z, 0}, {KeyCode::S, 1}, {KeyCode::X, 2}, {KeyCode::D, 3},
            {KeyCode::C, 4}, {KeyCode::V, 5}, {KeyCode::G, 6}, {KeyCode::B, 7},
            {KeyCode::H, 8}, {KeyCode::N, 9}, {KeyCode::J, 10}, {KeyCode::M, 11},
            {KeyCode::Q, 12}, {KeyCode::D2, 13}, {KeyCode::W, 14}, {KeyCode::D3, 15},
            {KeyCode::E, 16}, {KeyCode::R, 17}, {KeyCode::D5, 18}, {KeyCode::T, 19},
            {KeyCode::D6, 20}, {KeyCode::Y, 21}, {KeyCode::D7, 22}, {KeyCode::U, 23},
            {KeyCode::I, 24},
        };
        for (const auto& row : kRows) {
            if (event.key == row.key) {
                const int note = base_octave_ * 12 + 12 + row.semitone;
                if (note >= lowest_note_ && note <= highest_note_ && keys_note_ != note) {
                    if (keys_note_ >= 0) NoteOff(keys_note_);
                    keys_note_ = note;
                    NoteOn(note, 0.8f);
                }
                return true;
            }
        }
        return false;
    }

    case Event::Type::KeyUp: {
        if (keys_note_ >= 0) {
            NoteOff(keys_note_);
            keys_note_ = -1;
            return true;
        }
        return false;
    }

    default:
        return false;
    }
}

void PianoKeyboard::Render(Rendering::Renderer& renderer,
                           const Theme::Tokens& tokens) {
    if (bounds_.width < 20.0f || bounds_.height < 15.0f) {
        return;
    }
    int white_count = 0;
    for (int n = lowest_note_; n <= highest_note_; ++n) {
        if (!IsBlack(n)) ++white_count;
    }
    if (white_count == 0) return;
    const float white_w = bounds_.width / white_count;
    const float black_h = bounds_.height * 0.6f;
    const float black_w = white_w * 0.65f;
    const bool enabled = IsEnabled();
    const Theme::Color accent = enabled ? tokens.accent : tokens.muted;

    // White keys.
    int white_index = 0;
    for (int n = lowest_note_; n <= highest_note_; ++n) {
        if (IsBlack(n)) continue;
        const Layout::Rect key_rect{bounds_.x + white_index * white_w, bounds_.y,
                                    white_w - 1.0f, bounds_.height - 1.0f};
        const bool lit = active_notes_[n] || pressed_notes_[n];
        Theme::Color fill = tokens.foreground;
        if (lit) fill = accent;
        renderer.FillRect(key_rect, fill, 2.0f);
        renderer.StrokeRect(key_rect, tokens.border, 1.0f, 2.0f);
        ++white_index;
    }

    // Black keys over the seam between whites.
    white_index = 0;
    for (int n = lowest_note_; n <= highest_note_; ++n) {
        if (!IsBlack(n)) {
            ++white_index;
            continue;
        }
        const float bx = bounds_.x + white_index * white_w - black_w * 0.5f;
        const Layout::Rect key_rect{bx, bounds_.y, black_w, black_h};
        const bool lit = active_notes_[n] || pressed_notes_[n];
        Theme::Color fill = tokens.background;
        if (lit) fill = accent;
        renderer.FillRect(key_rect, fill, 2.0f);
        renderer.StrokeRect(key_rect, tokens.border, 1.0f, 2.0f);
    }

    if (IsFocusRingVisible()) {
        renderer.StrokeRect({bounds_.x - 2.0f, bounds_.y - 2.0f,
                             bounds_.width + 4.0f, bounds_.height + 4.0f},
                            tokens.ring, 1.5f, 4.0f);
    }
}

std::string PianoKeyboard::GetDebugText() const {
    return "PianoKeyboard range=" + std::to_string(lowest_note_) + "-" +
        std::to_string(highest_note_);
}

} // namespace XER::UI::Widgets
