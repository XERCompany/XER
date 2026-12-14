#ifndef XER_UI_WIDGETS_VOLUME_HUD_H
#define XER_UI_WIDGETS_VOLUME_HUD_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Volume HUD — the transient heads-up display macOS shows when you
// press the volume keys: a centered dark pill with the speaker glyph
// and a segmented level bar, appearing on change and fading out after
// a moment. Generalizes to any momentary parameter — mute state,
// monitor dim, metronome level.
//
// The segmented bar (not a continuous fill) is the hardware-media-key
// convention: segments quantize the level so a single keypress reads
// as exactly one step of change.
class VolumeHud final : public Widget {
public:
    static std::shared_ptr<VolumeHud> Create();

    // Flash the HUD with a new level 0..1; resets the fade timer.
    void ShowLevel(float level, bool muted = false);
    void SetSegmentCount(int segments) { segments_ = segments > 0 ? segments : 16; Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    VolumeHud();

    float level_ = 0.5f;
    bool muted_ = false;
    int segments_ = 16;
    double visible_clock_ = -1.0;  // seconds since shown; -1 hidden
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_VOLUME_HUD_H
