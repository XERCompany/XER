#pragma once

namespace XER::Audio::Synth {

// Anti-aliased analog-style oscillator. A naive geometric sawtooth or
// square wave has infinite harmonic content that folds back below
// Nyquist as inharmonic aliasing — audible as harshness and beating
// that moves against the pitch. PolyBLEP (polynomial bandlimited
// step, Valimaki et al.) corrects the waveform in the one-sample
// neighbourhood of each discontinuity with a residual of the ideal
// bandlimited step: cheap (a few multiplies at the discontinuity only)
// and effectively alias-free for musical fundamentals.
class SynthOscAnalog {
public:
    enum class Wave {
        SAW,
        SQUARE,
        TRIANGLE
    };

    void SetFrequency(float hz);
    void SetWave(Wave wave);
    // Pulse width for SQUARE, 0.05..0.95.
    void SetPulseWidth(float width);
    float Process(float sample_rate);
    void Reset();

private:
    // PolyBLEP residual at a discontinuity: t is the phase distance
    // from the discontinuity measured in samples (dt units).
    static float PolyBlep(float t, float dt);

    float frequency_hz_ = 440.0f;
    float phase_ = 0.0f;
    Wave wave_ = Wave::SAW;
    float pulse_width_ = 0.5f;
    // Integrator state for the triangle (leaky — a pure integrator
    // accumulates DC error).
    float tri_state_ = 0.0f;
};

}  // namespace XER::Audio::Synth
