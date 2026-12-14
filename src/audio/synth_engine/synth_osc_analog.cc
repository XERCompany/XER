#include "synth_osc_analog.h"

#include <algorithm>

namespace XER::Audio::Synth {

void SynthOscAnalog::SetFrequency(float hz) {
    frequency_hz_ = std::max(hz, 1.0f);
}

void SynthOscAnalog::SetWave(Wave wave) { wave_ = wave; }

void SynthOscAnalog::SetPulseWidth(float width) {
    pulse_width_ = std::clamp(width, 0.05f, 0.95f);
}

float SynthOscAnalog::PolyBlep(float t, float dt) {
    // Residual of the bandlimited step: applied ADDitively at a rising
    // discontinuity and SUBTRACTed at a falling one. t normalized to
    // sample units around the step.
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

float SynthOscAnalog::Process(float sample_rate) {
    if (sample_rate <= 0.0f) {
        return 0.0f;
    }
    const float dt = frequency_hz_ / sample_rate;
    float out = 0.0f;

    if (wave_ == Wave::SAW) {
        // Naive shape then the discontinuity correction at phase wrap.
        out = 2.0f * phase_ - 1.0f;
        out -= PolyBlep(phase_, dt);
    } else if (wave_ == Wave::SQUARE) {
        // Two discontinuities per period: the falling edge at the pulse
        // width point, the rising edge at wrap.
        out = phase_ < pulse_width_ ? 1.0f : -1.0f;
        out += PolyBlep(phase_, dt);
        float t2 = phase_ - pulse_width_;
        if (t2 < 0.0f) t2 += 1.0f;
        out -= PolyBlep(t2, dt);
    } else {
        // Triangle by leaky integration of the corrected square — the
        // integration removes the discontinuities, so the blep-
        // corrected square integrates to a nearly alias-free triangle.
        float square = phase_ < pulse_width_ ? 1.0f : -1.0f;
        square += PolyBlep(phase_, dt);
        float t2 = phase_ - pulse_width_;
        if (t2 < 0.0f) t2 += 1.0f;
        square -= PolyBlep(t2, dt);
        tri_state_ = 0.998f * tri_state_ + square * dt * 4.0f;
        out = tri_state_;
    }

    phase_ += dt;
    if (phase_ >= 1.0f) {
        phase_ -= 1.0f;
    }
    return out;
}

void SynthOscAnalog::Reset() {
    phase_ = 0.0f;
    tri_state_ = 0.0f;
}

}  // namespace XER::Audio::Synth
