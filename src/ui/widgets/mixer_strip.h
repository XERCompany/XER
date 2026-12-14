#ifndef XER_UI_WIDGETS_MIXER_STRIP_H
#define XER_UI_WIDGETS_MIXER_STRIP_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Mixer strip — one vertical channel of a mixing console: pan knob on
// top, fader with a level meter beside it in the middle, mute/solo
// buttons, and the channel label at the bottom. The layout order
// follows the hardware signal flow (input trim at the top, fader at
// the bottom) that every console from SSL to a Behringer X32 shares.
//
// The meter is fed post-fader levels by the host at audio rate; the
// fader uses the industry dB law where the upper half of the travel
// covers -inf..+12 with 0 dB at roughly 75% — the detent position a
// hand expects.
class MixerStrip final : public Widget {
public:
    static std::shared_ptr<MixerStrip> Create();

    void SetLabel(std::string label);

    // Fader gain in dB, -60..+12 (the console-standard throw).
    void SetGainDb(float db);
    float GetGainDb() const { return gain_db_; }
    void SetOnGainChanged(std::function<void(float)> callback);

    // Pan -1 (left) .. +1 (right).
    void SetPan(float pan);
    float GetPan() const { return pan_; }
    void SetOnPanChanged(std::function<void(float)> callback);

    void SetMuted(bool muted);
    bool IsMuted() const { return muted_; }
    void SetSoloed(bool soloed);
    bool IsSoloed() const { return soloed_; }
    void SetOnMuteChanged(std::function<void(bool)> callback);
    void SetOnSoloChanged(std::function<void(bool)> callback);

    // Post-fader peak level 0..1 per channel, fed by the host engine.
    void SetLevels(float left, float right);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    MixerStrip();

    enum class DragTarget { kNone, kFader, kPan };
    float GainToTravel(float db) const;
    float TravelToGain(float travel) const;
    Layout::Rect FaderRect() const;
    Layout::Rect PanRect() const;

    std::string label_;
    float gain_db_ = 0.0f;
    float pan_ = 0.0f;
    bool muted_ = false;
    bool soloed_ = false;
    float level_l_ = 0.0f;
    float level_r_ = 0.0f;
    // Smoothed meter ballistics — the eye can't track audio-rate peaks.
    float smooth_l_ = 0.0f;
    float smooth_r_ = 0.0f;
    DragTarget drag_ = DragTarget::kNone;
    std::function<void(float)> on_gain_changed_;
    std::function<void(float)> on_pan_changed_;
    std::function<void(bool)> on_mute_changed_;
    std::function<void(bool)> on_solo_changed_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_MIXER_STRIP_H
