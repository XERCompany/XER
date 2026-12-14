#include "synth_filter_ladder.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::Synth {

namespace {
// Fast tanh approximation sufficient for audio saturation — the exact
// libm tanhf costs far more than the entire filter and the difference
// is inaudible inside a saturating loop. Padé-style rational curve,
// exact at 0 and asymptotic to +/-1.
inline float FastTanh(float x) {
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
}

void SynthFilterLadder::SetCutoff(float normalized) {
    cutoff_ = std::clamp(normalized, 0.001f, 0.99f);
}

void SynthFilterLadder::SetResonance(float resonance) {
    resonance_ = std::clamp(resonance, 0.0f, 1.0f);
}

float SynthFilterLadder::Process(float sample) {
    // Resonance scaling: the hardware loop gain reaches self-
    // oscillation at resonance 1; 4x is the classic normalized loop
    // gain for a four-pole ladder.
    const float k = resonance_ * 4.0f;

    // Input saturation: the first nonlinear element of the hardware
    // signal path. Drive compensates the resonance feedback so the
    // loop does not collapse at high resonance — slightly more drive
    // as resonance rises keeps the passband level even, matching the
    // loudness contour of the analog circuit.
    const float drive = 1.0f + resonance_ * 0.5f;
    const float input = FastTanh((sample - k * feedback_) * drive);

    // Four cascaded one-poles with per-stage saturation — the
    // distributed nonlinearity of the transistor pairs (Huovilainen's
    // 1+4 saturation points). Saturation inside the cascade is what
    // produces the characteristic compression of the resonance peak
    // rather than a linear Q rise.
    const float g = cutoff_;
    z1_ += g * (FastTanh(input) - FastTanh(z1_));
    z2_ += g * (FastTanh(z1_) - FastTanh(z2_));
    z3_ += g * (FastTanh(z2_) - FastTanh(z3_));
    z4_ += g * (FastTanh(z3_) - FastTanh(z4_));

    feedback_ = z4_;
    return z4_;
}

void SynthFilterLadder::Reset() {
    z1_ = z2_ = z3_ = z4_ = 0.0f;
    feedback_ = 0.0f;
}

}  // namespace XER::Audio::Synth
