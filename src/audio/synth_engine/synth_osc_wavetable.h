#pragma once

#include <vector>

namespace XER::Audio::Synth {

// Wavetable oscillator with octave-mipmapped bandlimiting — the design
// validated across serious implementations (Surge, Serum): a single
// table played at high frequency aliases because its harmonics exceed
// Nyquist, and the fix is NOT to filter the output (the fold-back has
// already happened) but to precompute increasingly bandlimited
// variants of the table — one per octave of playback frequency — and
// read the variant whose harmonic content fits below Nyquist. Table
// selection is frequency-dependent only, so it needs no smoothing;
// crossfading between adjacent mip levels avoids the audible step when
// sweeping pitch across a boundary.
//
// Mip construction uses the project FFTEngine: forward FFT of the
// base table, zero the harmonics above the level's passband, inverse.
class SynthOscWavetable {
public:
    SynthOscWavetable();
    ~SynthOscWavetable();

    void SetTable(const std::vector<float>& table);
    // Rebuild the mipmap chain after SetTable. Called automatically
    // by SetTable; exposed for legacy callers.
    void BuildBandlimitedTable();
    void SetFrequency(float hz);
    void SetSampleRate(float sample_rate);
    float Process(float sample_rate);
    void Reset();

private:
    void BuildMipChain();
    // Cubic Hermite interpolation between table points — materially
    // better SNR than linear at small table sizes, cheap per sample.
    static float ReadCubic(const std::vector<float>& table, float pos);

    std::vector<float> table_;
    // mip_levels_[0] is the base table; each further level halves the
    // highest harmonic.
    std::vector<std::vector<float>> mip_levels_;
    float frequency_hz_ = 440.0f;
    float sample_rate_ = 44100.0f;
    float phase_ = 0.0f;
};

}  // namespace XER::Audio::Synth
