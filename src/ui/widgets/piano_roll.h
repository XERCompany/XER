#ifndef XER_UI_WIDGETS_PIANO_ROLL_H
#define XER_UI_WIDGETS_PIANO_ROLL_H

#include <functional>
#include <memory>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Piano roll — the MIDI note editor every DAW converged on: pitch on
// the vertical axis (top = high), time on the horizontal, notes as
// draggable/resizable bars, a keyboard strip on the left, and the
// playhead sweeping across during playback.
//
// Interaction follows the FL/Ableton consensus: click empty space to
// place a note of the snap length, drag a note body to move it in
// pitch and time, drag the right edge to resize, click a note with
// erase held (or right-click) to delete. The grid snaps to the beat
// subdivision; notes report through the change callback so a host can
// mirror them into a sequence model.
class PianoRoll final : public Widget {
public:
    struct Note {
        int pitch = 60;      // MIDI note number, 0-127
        float start = 0.0f;  // in beats
        float length = 1.0f; // in beats
        int velocity = 100;  // 1-127
    };

    static std::shared_ptr<PianoRoll> Create();

    void SetNotes(std::vector<Note> notes);
    const std::vector<Note>& GetNotes() const { return notes_; }
    void SetOnNotesChanged(std::function<void(const std::vector<Note>&)> callback);

    // Total length of the editable region in beats.
    void SetBeatCount(float beats);
    // Pitch range displayed; defaults to a typical 88-key window.
    void SetPitchRange(int low, int high);
    // Grid subdivision: 4 = quarter notes, 16 = sixteenths.
    void SetSnapDivision(int division) { snap_division_ = division > 0 ? division : 4; Invalidate(); }
    // Playback cursor in beats; the host advances it during transport.
    void SetPlayheadBeat(float beat) { playhead_beat_ = beat; Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    PianoRoll();

    Layout::Rect GridRect() const;
    int PitchAtY(float y) const;
    float BeatAtX(float x) const;
    float SnapBeat(float beat) const;
    // Index of the note under the point, and whether the point is on
    // its resize handle (right edge); -1 when empty space.
    int NoteAt(Layout::Point point, bool* on_resize_edge) const;
    void NotifyChanged();

    std::vector<Note> notes_;
    std::function<void(const std::vector<Note>&)> on_notes_changed_;
    float beat_count_ = 16.0f;
    int low_pitch_ = 21;   // A0
    int high_pitch_ = 108; // C8
    int snap_division_ = 4;
    float playhead_beat_ = -1.0f;

    int drag_index_ = -1;
    bool drag_resize_ = false;
    // Offset between the grab point and the note start, so a dragged
    // note doesn't jump its left edge to the cursor.
    float drag_beat_offset_ = 0.0f;
    int drag_pitch_offset_ = 0;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_PIANO_ROLL_H
