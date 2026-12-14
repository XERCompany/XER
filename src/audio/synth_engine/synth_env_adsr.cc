#include "synth_env_adsr.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::Synth {

void SynthEnvAdsr::Set(float attack_s, float decay_s, float sustain, float release_s) {
    attack_s_ = std::max(attack_s, 0.0001f);
    decay_s_ = std::max(decay_s, 0.0001f);
    sustain_ = std::clamp(sustain, 0.0f, 1.0f);
    release_s_ = std::max(release_s, 0.0001f);
}

void SynthEnvAdsr::NoteOn() {
    // Retriggering restarts from the CURRENT value rather than zero —
    // snapping to zero mid-release is an audible click. The analog
    // envelopes this models behave the same way: the capacitor holds
    // whatever charge it had.
    state_ = State::Attack;
}
void SynthEnvAdsr::NoteOff() { state_ = State::Release; }

float SynthEnvAdsr::Process(float sample_rate) {
    if (sample_rate <= 0.0f) {
        return value_;
    }
    // Exponential segment shapes — the analog RC-circuit behavior and
    // perceptually smoother than linear ramps, which sound abrupt at
    // the segment transitions because loudness perception is itself
    // logarithmic. The time constants are scaled so the exponential
    // reaches its target region in roughly the user-facing time
    // (the asymptotic tail is cut at the target crossing).
    switch (state_) {
        case State::Attack: {
            // Attack uses a slightly snappier curve: fast approach
            // then linear-ish top, the hybrid analog envelopes
            // actually produce.
            const float c = std::exp(-4.0f / (attack_s_ * sample_rate));
            value_ = 1.05f + (value_ - 1.05f) * c;
            if (value_ >= 1.0f) { value_ = 1.0f; state_ = State::Decay; }
            break;
        }
        case State::Decay: {
            const float c = std::exp(-4.0f / (decay_s_ * sample_rate));
            value_ = sustain_ + (value_ - sustain_) * c;
            if (value_ <= sustain_ + 0.001f) { value_ = sustain_; state_ = State::Sustain; }
            break;
        }
        case State::Sustain:
            value_ = sustain_;
            break;
        case State::Release: {
            const float c = std::exp(-4.0f / (release_s_ * sample_rate));
            // Decay toward a small negative offset — a pure approach
            // to zero asymptotes and never terminates the voice.
            value_ = (value_ + 0.05f) * c - 0.05f;
            if (value_ <= 0.0005f) { value_ = 0.0f; state_ = State::Idle; }
            break;
        }
        case State::Idle:
            value_ = 0.0f;
            break;
    }
    return value_;
}

}  // namespace XER::Audio::Synth
