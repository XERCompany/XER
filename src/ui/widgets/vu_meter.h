#ifndef XER_UI_WIDGETS_VU_METER_H
#define XER_UI_WIDGETS_VU_METER_H

#include <functional>
#include <memory>
#include <string>

#include "motion/motion.h"
#include "widgets/widget.h"

namespace XER::UI::Widgets {

// VU needle meter — the classic analog volume-unit meter, to the
// IEC 60268-17 / ANSI C16.5 ballistic standard: 300 ms integration
// time, meaning the needle reaches 99% of a steady 0 VU reference
// tone in 300 ms, rising AND returning. This is emphatically not a
// peak meter — the whole point of the VU ballistics is that it reads
// perceived loudness by averaging short transients away. (Transient
// monitoring belongs to the project's peak-reading level meter; the
// two meter types answer different questions.)
//
// Scale: the standard -20..+3 VU arc, 0 VU at the reference mark.
// Input is a linear amplitude (or dB via SetLevelDb); the widget
// integrates it with the standard ballistics, including the small
// mechanical overshoot a real d'Arsonval movement exhibits (the
// standard permits 1-1.5% overswing — reproduced as a light
// second-order needle response rather than a bare exponential).
class VuMeter final : public Widget {
public:
    static std::shared_ptr<VuMeter> Create();

    // Feed the instantaneous linear amplitude (0..1+). Call once per
    // audio block or per frame — the ballistics integrate internally
    // on Tick, so irregular feeding is fine.
    void SetLevel(float linear);
    // Convenience: feed in decibels relative to full scale.
    void SetLevelDb(float db);

    // The needle reading in VU units (-20..+3 scale range).
    float GetNeedleVu() const { return needle_vu_; }

    void SetCaption(std::string caption);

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
    VuMeter();

    // Level input state — the raw instantaneous amplitude being fed.
    float input_level_ = 0.0f;
    // Ballistic state: the integrated envelope the needle chases, and
    // the needle's own second-order mechanical state (position in VU
    // and angular velocity), reproducing the slight overswing of the
    // physical movement.
    float envelope_vu_ = -30.0f;
    float needle_vu_ = -30.0f;
    float needle_vel_ = 0.0f;

    std::string caption_;
    Layout::Rect bounds_{};
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_VU_METER_H
