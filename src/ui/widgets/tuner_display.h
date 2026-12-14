#ifndef XER_UI_WIDGETS_TUNER_DISPLAY_H
#define XER_UI_WIDGETS_TUNER_DISPLAY_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Tuner display — chromatic tuning meter (audio-ui Tuner model): the
// detected note name plus a cents-deviation needle. The host feeds
// analyzed pitch; the widget handles the display math.
//
// Conventions from stage tuners: cents scale ±50, the needle BUILDS
// confidence — a fresh detection snaps to pitch, then smoothing keeps
// the needle stable against vibrato (fast attack so the player sees
// response, slow release so the reading doesn't jitter). In-tune is
// a ±3 cent green band — the standard "close enough" window.
class TunerDisplay final : public Widget {
public:
    static std::shared_ptr<TunerDisplay> Create();

    // Feed a detected frequency in Hz; <= 0 means "no pitch".
    void SetFrequency(float hz);
    // A440 reference is adjustable (orchestras tune to 442/443).
    void SetReferenceA4(float hz);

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
    TunerDisplay();

    float frequency_ = 0.0f;
    float reference_a4_ = 440.0f;
    float smooth_cents_ = 0.0f;   // smoothed deviation display state
    bool has_pitch_ = false;
    double silent_clock_ = 0.0;

    Layout::Rect bounds_{};
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_TUNER_DISPLAY_H
