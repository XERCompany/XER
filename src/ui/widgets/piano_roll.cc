#include "piano_roll.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kKeyboardWidth = 48.0f;
constexpr float kResizeEdgeWidth = 6.0f;

bool IsBlackKey(int pitch) {
    switch (pitch % 12) {
    case 1: case 3: case 6: case 8: case 10:
        return true;
    default:
        return false;
    }
}
} // namespace

PianoRoll::PianoRoll() = default;

std::shared_ptr<PianoRoll> PianoRoll::Create() {
    return std::shared_ptr<PianoRoll>(new PianoRoll());
}

void PianoRoll::SetNotes(std::vector<Note> notes) {
    notes_ = std::move(notes);
    Invalidate();
}

void PianoRoll::SetOnNotesChanged(
    std::function<void(const std::vector<Note>&)> callback) {
    on_notes_changed_ = std::move(callback);
}

void PianoRoll::SetBeatCount(float beats) {
    beat_count_ = std::max(1.0f, beats);
    Invalidate();
}

void PianoRoll::SetPitchRange(int low, int high) {
    low_pitch_ = std::clamp(low, 0, 127);
    high_pitch_ = std::clamp(high, low_pitch_, 127);
    Invalidate();
}

void PianoRoll::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

Layout::Size PianoRoll::GetMinSize() const { return {200.0f, 120.0f}; }
Layout::Size PianoRoll::GetPreferredSize() const { return {640.0f, 360.0f}; }
Layout::Size PianoRoll::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void PianoRoll::Tick(double) {}

Layout::Rect PianoRoll::GridRect() const {
    const auto b = GetBounds();
    return {b.x + kKeyboardWidth, b.y, b.width - kKeyboardWidth, b.height};
}

int PianoRoll::PitchAtY(float y) const {
    const auto grid = GridRect();
    const int rows = high_pitch_ - low_pitch_ + 1;
    const float row_h = grid.height / static_cast<float>(rows);
    if (row_h <= 0.0f) return low_pitch_;
    const int row = static_cast<int>((y - grid.y) / row_h);
    // Row 0 at the top is the highest pitch.
    return std::clamp(high_pitch_ - row, low_pitch_, high_pitch_);
}

float PianoRoll::BeatAtX(float x) const {
    const auto grid = GridRect();
    if (grid.width <= 0.0f) return 0.0f;
    return (x - grid.x) / grid.width * beat_count_;
}

float PianoRoll::SnapBeat(float beat) const {
    const float step = 4.0f / static_cast<float>(snap_division_);
    return std::round(beat / step) * step;
}

int PianoRoll::NoteAt(Layout::Point point, bool* on_resize_edge) const {
    const auto grid = GridRect();
    const int rows = high_pitch_ - low_pitch_ + 1;
    const float row_h = grid.height / static_cast<float>(rows);
    if (on_resize_edge) *on_resize_edge = false;
    for (int i = static_cast<int>(notes_.size()) - 1; i >= 0; --i) {
        const Note& n = notes_[i];
        if (n.pitch < low_pitch_ || n.pitch > high_pitch_) continue;
        const float nx = grid.x + n.start / beat_count_ * grid.width;
        const float nw = n.length / beat_count_ * grid.width;
        const float ny = grid.y + (high_pitch_ - n.pitch) * row_h;
        const Layout::Rect nr{nx, ny + 1.0f, nw, row_h - 2.0f};
        if (nr.Contains(point)) {
            if (on_resize_edge) {
                *on_resize_edge = point.x >= nx + nw - kResizeEdgeWidth;
            }
            return i;
        }
    }
    return -1;
}

void PianoRoll::NotifyChanged() {
    Invalidate();
    if (on_notes_changed_) {
        on_notes_changed_(notes_);
    }
}

bool PianoRoll::HandleEvent(const Event& event) {
    const auto grid = GridRect();
    switch (event.type) {
    case Event::Type::MouseDown: {
        if (!grid.Contains(event.position)) return false;
        bool on_edge = false;
        const int hit = NoteAt(event.position, &on_edge);
        if (hit >= 0) {
            drag_index_ = hit;
            drag_resize_ = on_edge;
            const Note& n = notes_[hit];
            drag_beat_offset_ = BeatAtX(event.position.x) - n.start;
            drag_pitch_offset_ = PitchAtY(event.position.y) - n.pitch;
        } else {
            // Empty space: place a note of one snap step.
            Note n;
            n.pitch = PitchAtY(event.position.y);
            n.start = SnapBeat(BeatAtX(event.position.x));
            n.length = 4.0f / static_cast<float>(snap_division_);
            notes_.push_back(n);
            drag_index_ = static_cast<int>(notes_.size()) - 1;
            drag_resize_ = true;  // dragging out the length, the way
                                  // every DAW's pencil tool behaves
            drag_beat_offset_ = 0.0f;
            drag_pitch_offset_ = 0;
            NotifyChanged();
        }
        return true;
    }
    case Event::Type::MouseMove: {
        if (drag_index_ < 0 ||
            drag_index_ >= static_cast<int>(notes_.size())) {
            return drag_index_ >= 0;
        }
        Note& n = notes_[drag_index_];
        if (drag_resize_) {
            const float end = SnapBeat(BeatAtX(event.position.x));
            const float min_len = 4.0f / static_cast<float>(snap_division_);
            n.length = std::max(min_len, end - n.start);
        } else {
            n.start = std::clamp(
                SnapBeat(BeatAtX(event.position.x) - drag_beat_offset_),
                0.0f, std::max(0.0f, beat_count_ - n.length));
            n.pitch = std::clamp(
                PitchAtY(event.position.y) - drag_pitch_offset_, 0, 127);
        }
        NotifyChanged();
        return true;
    }
    case Event::Type::MouseUp: {
        if (drag_index_ >= 0) {
            drag_index_ = -1;
            drag_resize_ = false;
            return true;
        }
        return false;
    }
    case Event::Type::MouseWheel: {
        if (!grid.Contains(event.position)) return false;
        // Shift+wheel over a note steps its velocity one MIDI step per
        // notch — the Nota/Cakewalk lane convention lifted onto the
        // grid so a lane panel isn't required for the common tweak.
        if (event.is_shift) {
            bool on_edge = false;
            const int hit = NoteAt(event.position, &on_edge);
            if (hit >= 0) {
                Note& n = notes_[hit];
                const int delta = event.wheel_delta > 0 ? 1 : -1;
                n.velocity = std::clamp(n.velocity + delta, 1, 127);
                NotifyChanged();
                return true;
            }
            return false;
        }
        return false;
    }
    default:
        return false;
    }
}

void PianoRoll::Render(Rendering::Renderer& renderer,
                       const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;
    const auto grid = GridRect();
    const int rows = high_pitch_ - low_pitch_ + 1;
    if (rows <= 0) return;
    const float row_h = grid.height / static_cast<float>(rows);

    renderer.FillRect(b, tokens.surface, tokens.radius_medium);
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_medium);

    renderer.PushClip(b);

    // Row shading: black-key rows darker, the horizontal stripes every
    // DAW uses to orient the eye.
    for (int row = 0; row < rows; ++row) {
        const int pitch = high_pitch_ - row;
        const float y = grid.y + row * row_h;
        if (IsBlackKey(pitch)) {
            Theme::Color shade = tokens.background;
            shade.a *= 0.55f;
            renderer.FillRect({grid.x, y, grid.width, row_h}, shade, 0.0f);
        }
        // Row separator.
        Theme::Color sep = tokens.border;
        sep.a *= 0.35f;
        renderer.DrawLine({grid.x, y}, {grid.x + grid.width, y}, sep, 1.0f);
    }

    // Beat grid: stronger line on each beat, weaker on subdivisions.
    const int subdiv = snap_division_ / 4 > 0 ? snap_division_ / 4 : 1;
    const int total_lines = static_cast<int>(beat_count_ * subdiv) + 1;
    for (int i = 0; i <= total_lines; ++i) {
        const float beat = static_cast<float>(i) / subdiv;
        if (beat > beat_count_) break;
        const float x = grid.x + beat / beat_count_ * grid.width;
        const bool on_beat = (i % subdiv) == 0;
        Theme::Color lc = tokens.border;
        lc.a *= on_beat ? 0.8f : 0.3f;
        renderer.DrawLine({x, grid.y}, {x, grid.y + grid.height}, lc, 1.0f);
    }

    // Keyboard strip.
    renderer.FillRect({b.x, b.y, kKeyboardWidth, b.height}, tokens.background, 0.0f);
    for (int row = 0; row < rows; ++row) {
        const int pitch = high_pitch_ - row;
        const float y = grid.y + row * row_h;
        if (IsBlackKey(pitch)) {
            renderer.FillRect({b.x, y, kKeyboardWidth * 0.62f, row_h},
                              tokens.foreground, 0.0f);
        } else {
            renderer.StrokeRect({b.x, y, kKeyboardWidth - 1.0f, row_h},
                                tokens.border, 1.0f, 0.0f);
        }
        // Label the C's — the universal piano-roll landmark.
        if (pitch % 12 == 0 && row_h >= 10.0f) {
            Rendering::TextStyle style;
            style.size = std::min(9.0f, row_h - 2.0f);
            style.color = tokens.muted;
            const std::string label = "C" + std::to_string(pitch / 12 - 1);
            renderer.DrawText(label, {b.x + 3.0f, y + 1.0f, kKeyboardWidth - 6.0f, row_h}, style);
        }
    }
    renderer.DrawLine({b.x + kKeyboardWidth, b.y},
                      {b.x + kKeyboardWidth, b.y + b.height},
                      tokens.border, 1.0f);

    // Notes.
    for (int i = 0; i < static_cast<int>(notes_.size()); ++i) {
        const Note& n = notes_[i];
        if (n.pitch < low_pitch_ || n.pitch > high_pitch_) continue;
        const float nx = grid.x + n.start / beat_count_ * grid.width;
        const float nw = std::max(3.0f, n.length / beat_count_ * grid.width);
        const float ny = grid.y + (high_pitch_ - n.pitch) * row_h;
        const Layout::Rect nr{nx, ny + 1.0f, nw, row_h - 2.0f};
        Theme::Color fill = tokens.accent;
        // Velocity shades the note: soft notes recede, loud ones pop.
        const float v = std::clamp(n.velocity / 127.0f, 0.0f, 1.0f);
        fill.a *= 0.45f + 0.55f * v;
        renderer.FillRect(nr, fill, 2.0f);
        if (i == drag_index_) {
            renderer.StrokeRect(nr, tokens.foreground, 1.0f, 2.0f);
        }
    }

    // Playhead.
    if (playhead_beat_ >= 0.0f && playhead_beat_ <= beat_count_) {
        const float px = grid.x + playhead_beat_ / beat_count_ * grid.width;
        renderer.DrawLine({px, grid.y}, {px, grid.y + grid.height},
                          tokens.accent, 1.5f);
    }

    renderer.PopClip();
}

} // namespace XER::UI::Widgets
