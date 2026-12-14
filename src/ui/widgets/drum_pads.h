#ifndef XER_UI_WIDGETS_DRUM_PADS_H
#define XER_UI_WIDGETS_DRUM_PADS_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Drum pads — the MPC-style pad grid (audio-ui Pad model): struck by
// pointer with velocity from strike position (bottom edge = hardest,
// matching the keyboard convention), choke groups where striking one
// pad silences the others in its group (closed hat choking open hat).
// Pads flash on strike with a fast-decay release so hits read even on
// quick playing.
class DrumPads final : public Widget {
public:
    static std::shared_ptr<DrumPads> Create();

    void Resize(int rows, int cols);
    void SetPadLabel(int index, std::string label);
    void SetPadColor(int index, float r, float g, float b);
    // Choke group: striking a pad silences others sharing its nonzero
    // group id (the hi-hat rule).
    void SetPadChokeGroup(int index, int group);
    // Map pad index → MIDI-style note for the callback payload.
    void SetPadNote(int index, int note);

    // Display role: flash a pad driven externally (sequence playback).
    void FlashPad(int index, float intensity = 1.0f);

    void SetOnPadStrike(std::function<void(int note, float velocity)> cb);
    void SetOnPadRelease(std::function<void(int note)> cb);
    void SetOnChoke(std::function<void(int group)> cb);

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
    DrumPads();

    struct Pad {
        std::string label;
        float r = 0.5f, g = 0.5f, b = 0.5f;
        int choke_group = 0;
        int note = -1;
        float flash = 0.0f;    // 1 on strike, fast decay
        bool pressed = false;
    };

    int rows_ = 2;
    int cols_ = 4;
    std::vector<Pad> pads_;
    int mouse_pad_ = -1;

    Layout::Rect bounds_{};
    std::function<void(int, float)> on_strike_;
    std::function<void(int)> on_release_;
    std::function<void(int)> on_choke_;

    int PadAt(const Layout::Point& pos) const;
    Layout::Rect PadRect(int index) const;
    void Strike(int index, float velocity);
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_DRUM_PADS_H
