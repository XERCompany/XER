#include "vu_meter.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
// VU scale geometry: -20..+3 VU mapped onto a 90-degree arc.
constexpr float kVuMin = -20.0f;
constexpr float kVuMax = 3.0f;
// Digital alignment: 0 VU is anchored at -20 dBFS (the common
// broadcast digital reference), so a full-scale digital signal reads
// about +3 — the top of the red zone.
constexpr float kReferenceDbfs = -20.0f;

float LinearToVu(float linear) {
    if (linear < 1e-6f) {
        return -40.0f;
    }
    const float dbfs = 20.0f * std::log10(linear);
    return dbfs - kReferenceDbfs;
}
} // namespace

VuMeter::VuMeter() = default;

std::shared_ptr<VuMeter> VuMeter::Create() {
    return std::shared_ptr<VuMeter>(new VuMeter());
}

void VuMeter::SetLevel(float linear) {
    input_level_ = std::clamp(linear, 0.0f, 4.0f);
}
void VuMeter::SetLevelDb(float db) {
    input_level_ = std::pow(10.0f, db / 20.0f);
}

void VuMeter::SetCaption(std::string caption) {
    caption_ = std::move(caption);
    Invalidate();
}

void VuMeter::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size VuMeter::GetMinSize() const { return {90.0f, 60.0f}; }
Layout::Size VuMeter::GetPreferredSize() const { return {150.0f, 95.0f}; }
Layout::Size VuMeter::GetMaxSize() const { return {100000.0f, 100000.0f}; }

void VuMeter::Tick(double dt_seconds) {
    if (dt_seconds <= 0.0) {
        return;
    }
    const float dt = static_cast<float>(std::min(dt_seconds, 0.1));

    // Stage 1 — the electrical integration. IEC 60268-17: the needle
    // must indicate 99% of a suddenly applied reference tone within
    // 300 ms (±10%). A one-pole envelope with tau = 65 ms reaches 99%
    // at 300 ms (t = 4.6·tau). The SAME constant applies on the way
    // down — VU ballistics are symmetric, unlike a peak meter.
    constexpr float kTau = 0.065f;
    const float target_vu = LinearToVu(input_level_);
    const float alpha = 1.0f - std::exp(-dt / kTau);
    envelope_vu_ += (target_vu - envelope_vu_) * alpha;

    // Stage 2 — the mechanical movement. A real d'Arsonval needle is
    // a damped second-order system: it slightly overswings (the
    // standard permits about 1-1.5%) before settling, which is exactly
    // the visual character that separates a VU from a bargraph. Spring
    // tuned so the compound response (envelope + needle) still meets
    // the 300 ms requirement.
    constexpr float kWn = 30.0f;    // rad/s — fast relative to the 65ms envelope
    constexpr float kZeta = 0.75f;  // small overshoot, as the standard allows
    const float accel = kWn * kWn * (envelope_vu_ - needle_vu_) -
        2.0f * kZeta * kWn * needle_vel_;
    needle_vel_ += accel * dt;
    needle_vu_ += needle_vel_ * dt;

    // Input decays toward silence so a stopped feed drops the needle
    // instead of freezing it.
    input_level_ *= std::exp(-dt / 0.3f);

    Invalidate();
}

bool VuMeter::HandleEvent(const Event&) {
    return false;  // display-only widget
}

void VuMeter::Render(Rendering::Renderer& renderer,
                     const Theme::Tokens& tokens) {
    if (bounds_.width < 20.0f || bounds_.height < 16.0f) {
        return;
    }
    const bool enabled = IsEnabled();

    // Dial geometry: the needle pivots below the card; the arc spans
    // 90 degrees centered on vertical.
    const float cx = bounds_.x + bounds_.width / 2.0f;
    const float cy = bounds_.y + bounds_.height * 0.92f;
    const float radius = std::min(bounds_.width * 0.44f, bounds_.height * 0.78f);
    if (radius <= 4.0f) {
        return;
    }

    const Theme::Color face = enabled ? tokens.surface : tokens.background;
    const Theme::Color ink = enabled ? tokens.foreground : tokens.muted;
    const Theme::Color dim = tokens.muted;

    // Card.
    renderer.FillRect({bounds_.x + 2.0f, bounds_.y + 2.0f,
                       bounds_.width - 4.0f, bounds_.height - 4.0f},
                      face, 6.0f);
    renderer.StrokeRect({bounds_.x + 2.0f, bounds_.y + 2.0f,
                         bounds_.width - 4.0f, bounds_.height - 4.0f},
                        tokens.border, 1.0f, 6.0f);

    // Scale arc — drawn as tick segments. The red zone starts at 0 VU,
    // the defining visual feature of the standard scale.
    constexpr int kTicks = 24;
    const float span = 1.5707963f;  // 90 degrees
    for (int i = 0; i <= kTicks; ++i) {
        const float vu = kVuMin + (kVuMax - kVuMin) * i / kTicks;
        const float angle = -span / 2.0f + span * i / kTicks - 1.5707963f;
        const bool red = vu >= 0.0f;
        const float inner = radius * (i % 4 == 0 ? 0.74f : 0.82f);
        const float outer = radius * 0.92f;
        const float sa = std::sin(angle), ca = -std::cos(angle);
        Theme::Color tick_color = red ? tokens.accent : dim;
        renderer.DrawLine(
            {cx + sa * inner, cy + ca * inner},
            {cx + sa * outer, cy + ca * outer},
            tick_color, i % 4 == 0 ? 1.6f : 1.0f);
    }

    // Numeric legends at the end points and the reference.
    Rendering::TextStyle legend;
    legend.size = 9.0f;
    legend.color = dim;
    renderer.DrawText("-20", {cx - radius * 0.72f - 10.0f, cy - radius * 0.52f,
                              20.0f, 11.0f}, legend);
    renderer.DrawText("+3", {cx + radius * 0.72f - 6.0f, cy - radius * 0.52f,
                             20.0f, 11.0f}, legend);
    Rendering::TextStyle zero_style;
    zero_style.size = 9.0f;
    zero_style.color = tokens.accent;
    renderer.DrawText("0", {cx + radius * 0.36f, cy - radius * 0.72f,
                            12.0f, 11.0f}, zero_style);

    // The needle itself.
    const float clamped = std::clamp(needle_vu_, kVuMin, kVuMax + 1.5f);
    const float frac = (clamped - kVuMin) / (kVuMax - kVuMin);
    const float angle = -span / 2.0f + span * frac - 1.5707963f;
    const float sa = std::sin(angle), ca = -std::cos(angle);
    const float len = radius * 0.86f;
    renderer.DrawLine(
        {cx, cy},
        {cx + sa * len, cy + ca * len},
        ink, 1.6f);
    // Pivot cap.
    renderer.FillRect({cx - 3.0f, cy - 3.0f, 6.0f, 6.0f}, ink, 3.0f);

    // Caption.
    if (!caption_.empty()) {
        Rendering::TextStyle cap;
        cap.size = 10.0f;
        cap.color = dim;
        renderer.DrawText(caption_,
                          {bounds_.x + 6.0f, bounds_.y + 4.0f,
                           bounds_.width - 12.0f, 13.0f}, cap);
    }
}

std::string VuMeter::GetDebugText() const {
    return "VuMeter needle=" + std::to_string(needle_vu_) + "VU";
}

} // namespace XER::UI::Widgets
