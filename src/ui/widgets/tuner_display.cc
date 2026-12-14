#include "tuner_display.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr const char* kNoteNames[12] =
    {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
constexpr float kInTuneCents = 3.0f;
constexpr float kCentsRange = 50.0f;
} // namespace

TunerDisplay::TunerDisplay() = default;

std::shared_ptr<TunerDisplay> TunerDisplay::Create() {
    return std::shared_ptr<TunerDisplay>(new TunerDisplay());
}

void TunerDisplay::SetFrequency(float hz) {
    frequency_ = hz;
    has_pitch_ = hz > 0.0f;
    if (has_pitch_) {
        silent_clock_ = 0.0;
    }
    Invalidate();
}

void TunerDisplay::SetReferenceA4(float hz) {
    reference_a4_ = std::clamp(hz, 415.0f, 466.0f);
    Invalidate();
}

void TunerDisplay::Layout(const Layout::Rect& bounds) {
    bounds_ = bounds;
}

Layout::Size TunerDisplay::GetMinSize() const { return {80.0f, 50.0f}; }
Layout::Size TunerDisplay::GetPreferredSize() const { return {160.0f, 90.0f}; }
Layout::Size TunerDisplay::GetMaxSize() const { return {100000.0f, 200.0f}; }

void TunerDisplay::Tick(double dt_seconds) {
    if (!has_pitch_) {
        silent_clock_ += dt_seconds;
    }
    // Needle smoothing: fast attack so the response reads instantly,
    // slow release so vibrato doesn't shake the reading apart.
    // (Computed toward the current target in Render-independent state.)
    if (has_pitch_) {
        const float midi = 69.0f + 12.0f *
            std::log2(frequency_ / reference_a4_);
        const float nearest = std::round(midi);
        const float target = (midi - nearest) * 100.0f;
        const float attack = 1.0f - std::exp(-static_cast<float>(dt_seconds) / 0.05f);
        const float release = 1.0f - std::exp(-static_cast<float>(dt_seconds) / 0.25f);
        const float k = std::fabs(target) > std::fabs(smooth_cents_) ? attack : release;
        smooth_cents_ += (target - smooth_cents_) * k;
    }
    Invalidate();
}

bool TunerDisplay::HandleEvent(const Event&) {
    return false;  // display-only
}

void TunerDisplay::Render(Rendering::Renderer& renderer,
                          const Theme::Tokens& tokens) {
    if (bounds_.width < 40.0f || bounds_.height < 30.0f) {
        return;
    }
    const float pad = 8.0f;
    const Layout::Rect inner{bounds_.x + pad, bounds_.y + pad,
                             bounds_.width - 2.0f * pad,
                             bounds_.height - 2.0f * pad};
    renderer.FillRect(inner, tokens.surface, 4.0f);
    renderer.StrokeRect(inner, tokens.border, 1.0f, 4.0f);

    const bool active = has_pitch_ && IsEnabled() && silent_clock_ < 0.5;

    // Cents meter — horizontal bar across the bottom half: center is
    // in tune, edges are ±50 cents.
    const float meter_h = std::min(24.0f, inner.height * 0.35f);
    const Layout::Rect meter{inner.x + 8.0f,
                             inner.y + inner.height - meter_h - 4.0f,
                             inner.width - 16.0f, meter_h};

    // In-tune green band ±3 cents at center.
    const float band_half = meter.width * (kInTuneCents / kCentsRange) * 0.5f;
    const float cx = meter.x + meter.width * 0.5f;
    Theme::Color band = tokens.accent;
    band.a *= 0.3f;
    renderer.FillRect({cx - band_half, meter.y, band_half * 2.0f, meter.height},
                      band, 2.0f);

    // Scale ticks at ±25/±50 cents.
    Theme::Color tick_color = tokens.muted;
    tick_color.a *= 0.6f;
    for (const float frac : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f}) {
        const float tx = cx + frac * meter.width * 0.5f;
        renderer.DrawLine({tx, meter.y}, {tx, meter.y + 4.0f}, tick_color, 1.0f);
    }

    if (active) {
        // Needle — vertical bar at the smoothed deviation.
        const float clamped = std::clamp(smooth_cents_, -kCentsRange, kCentsRange);
        const float nx = cx + (clamped / kCentsRange) * meter.width * 0.5f;
        const bool in_tune = std::fabs(smooth_cents_) <= kInTuneCents;
        Theme::Color needle = in_tune ? tokens.accent : tokens.foreground;
        renderer.FillRect({nx - 1.5f, meter.y, 3.0f, meter.height}, needle, 1.0f);

        // Note name — big, center of the upper area.
        const float midi = 69.0f + 12.0f * std::log2(frequency_ / reference_a4_);
        const int nearest = static_cast<int>(std::round(midi));
        const int note_index = ((nearest % 12) + 12) % 12;
        const int octave = nearest / 12 - 1;
        const std::string label = std::string(kNoteNames[note_index]) +
            std::to_string(octave);
        Rendering::TextStyle big;
        big.size = std::min(28.0f, inner.height * 0.4f);
        big.color = in_tune ? tokens.accent : tokens.foreground;
        big.weight = 600;
        const auto measured = renderer.MeasureText(label, big);
        renderer.DrawText(label,
                          {inner.x + (inner.width - measured.width) * 0.5f,
                           inner.y + 4.0f, measured.width + 2.0f,
                           measured.height + 2.0f}, big);
    } else {
        Rendering::TextStyle idle;
        idle.size = 12.0f;
        idle.color = tokens.muted;
        renderer.DrawText("--",
                          {inner.x + inner.width * 0.5f - 8.0f, inner.y + 8.0f,
                           24.0f, 20.0f}, idle);
    }
}

std::string TunerDisplay::GetDebugText() const {
    return "TunerDisplay " + std::to_string(static_cast<int>(frequency_)) + "Hz";
}

} // namespace XER::UI::Widgets
