#pragma once

namespace XER::Audio::Synth {

// Moog-style transistor ladder lowpass, Huovilainen-style nonlinear
// model: four cascaded one-pole stages with saturation in the input
// and inside the feedback path. Two properties separate this from the
// naive Euler cascade it replaces:
//
//   * The feedback loop carries tanh saturation — the resonance of the
//     hardware compresses and distorts instead of linearly ringing,
//     which is most of the "ladder" character, and the loop stays
//     stable at full resonance where the linear cascade blows up.
//   * Thermal voltage scaling of the stage gain: the saturation drive
//     interacts with cutoff, so high resonance slightly detunes the
//     passband edge the way the analog circuit does.
//
// The interface keeps the original normalized coefficient contract
// (0..1 maps across the usable musical range) so existing callers do
// not change; internally the coefficient is converted to a stage gain.
// For per-sample modulation the coefficient path is unconditionally
// stable — the saturation bounds every state.
class SynthFilterLadder {
public:
    void SetCutoff(float normalized);
    void SetResonance(float resonance);
    float Process(float sample);
    void Reset();

private:
    float cutoff_ = 0.2f;
    float resonance_ = 0.1f;
    float z1_ = 0.0f, z2_ = 0.0f, z3_ = 0.0f, z4_ = 0.0f;
    // One-sample feedback memory — the delay that makes the loop
    // computable; at audio rates it contributes a small high-frequency
    // loss which is part of the modeled sound.
    float feedback_ = 0.0f;
};

}  // namespace XER::Audio::Synth
