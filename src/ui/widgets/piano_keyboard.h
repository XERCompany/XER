#ifndef XER_UI_WIDGETS_PIANO_KEYBOARD_H
#define XER_UI_WIDGETS_PIANO_KEYBOARD_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Piano keyboard — the MIDI note input/display widget (audio-ui
// Piano model). Renders the standard white/black key layout over a
// configurable octave range.
//
// Two roles in one widget, following how keyboards are actually used:
//   * Input: mouse/touch press plays notes (velocity mapped from the
//     vertical press position — bottom of key = harder, as in every
//     software keyboard), keys slide horizontally for legato glides.
//   * Display: externally-driven note highlighting (SetNoteActive)
//     for visualizing sequenced or incoming MIDI.
// Keyboard shortcuts: two rows map like a tracker (AWSEDFTGYHUJ =
// black keys, ZSXDCVGBHNJM = white keys in the classic layout) with
// octave shift on Z/X.
class PianoKeyboard final : public Widget {
public:
    static std::shared_ptr<PianoKeyboard> Create();

    void SetRange(int lowest_note, int highest_note);  // MIDI notes
    int GetLowestNote() const { return lowest_note_; }

    // Input callbacks — note on/off with velocity 0..1.
    void SetOnNoteOn(std::function<void(int note, float velocity)> callback);
    void SetOnNoteOff(std::function<void(int note)> callback);

    // Display role: highlight notes driven externally (sequence/MIDI).
    void SetNoteActive(int note, bool active);
    void ClearActiveNotes();

    // Computer-keyboard octave for note typing.
    void SetBaseOctave(int octave);  // octave of the typing rows, 0-8

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

    std::string GetDebugText() const override;

private:
    PianoKeyboard();

    static bool IsBlack(int note);
    int NoteAt(const Layout::Point& pos) const;

    int lowest_note_ = 48;   // C3
    int highest_note_ = 72;  // C5
    int base_octave_ = 4;

    bool active_notes_[128] = {};
    bool pressed_notes_[128] = {};   // mouse/keyboard-driven
    int mouse_note_ = -1;
    int keys_note_ = -1;

    Layout::Rect bounds_{};
    std::function<void(int, float)> on_note_on_;
    std::function<void(int)> on_note_off_;

    void NoteOn(int note, float velocity);
    void NoteOff(int note);
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_PIANO_KEYBOARD_H
