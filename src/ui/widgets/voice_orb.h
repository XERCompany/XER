#ifndef XER_UI_WIDGETS_VOICE_ORB_H
#define XER_UI_WIDGETS_VOICE_ORB_H

#include <memory>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Voice orb — the circular voice-activity visualization that became
// the standard "the agent is listening/speaking" indicator (ElevenLabs
// orbs, Siri, voice assistants generally): a soft glowing sphere whose
// radius, bloom and surface ripple follow the live audio level, with
// distinct idle/listening/speaking states.
//
// The rendering is layered radial falloff — core, inner glow, outer
// bloom — because the orb must read as emitted light rather than a
// flat circle. Level input is fed by the host at audio rate; the orb
// smooths it with asymmetric ballistics so the motion breathes
// instead of flickering.
class VoiceOrb final : public Widget {
public:
    enum class State { Idle, Listening, Speaking };

    static std::shared_ptr<VoiceOrb> Create();

    void SetState(State state) { state_ = state; Invalidate(); }
    State GetState() const { return state_; }
    // Live audio level 0..1, fed by the host engine.
    void SetLevel(float level);
    // Accent hue 0..1 — the orb's color identity.
    void SetHue(float hue) { hue_ = hue; Invalidate(); }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    VoiceOrb();

    State state_ = State::Idle;
    float level_ = 0.0f;
    float smooth_level_ = 0.0f;
    float hue_ = 0.58f;
    double phase_ = 0.0;  // idle breathing phase
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_VOICE_ORB_H
