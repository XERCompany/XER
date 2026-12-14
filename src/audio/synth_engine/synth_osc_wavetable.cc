#include "synth_osc_wavetable.h"

#include "../dsp_algorithms/dsp_fft_engine.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace XER::Audio::Synth {

SynthOscWavetable::SynthOscWavetable() = default;
SynthOscWavetable::~SynthOscWavetable() = default;

void SynthOscWavetable::SetTable(const std::vector<float>& table) {
    table_ = table;
    BuildMipChain();
}

void SynthOscWavetable::SetFrequency(float hz) {
    frequency_hz_ = std::max(hz, 1.0f);
}

void SynthOscWavetable::SetSampleRate(float sample_rate) {
    sample_rate_ = std::max(sample_rate, 1000.0f);
}

namespace {
bool IsPowerOfTwo(size_t n) {
    return n >= 64 && (n & (n - 1)) == 0;
}
}

void SynthOscWavetable::BuildMipChain() {
    mip_levels_.clear();
    if (table_.empty()) {
        // Default saw — same content the legacy fallback produced.
        table_.assign(2048, 0.0f);
        for (size_t i = 0; i < table_.size(); ++i) {
            table_[i] = 2.0f * static_cast<float>(i) /
                            static_cast<float>(table_.size()) - 1.0f;
        }
    }
    mip_levels_.push_back(table_);

    // Mip chain needs a power-of-two table for the FFT path; odd-sized
    // custom tables play unprotected from the base level.
    if (!IsPowerOfTwo(table_.size())) return;

    const size_t n = table_.size();
    DSP::FFTEngine fft(n);
    if (!fft.Forward(table_.data(), n)) return;
    const auto base_spectrum = fft.GetSpectrum();

    // Build levels until only the fundamental remains — each level
    // keeps harmonics 1..(n/2^(level+2)) i.e. halves the passband.
    for (size_t keep = n / 4; keep >= 2; keep /= 2) {
        DSP::FFTEngine level_fft(n);
        level_fft.Forward(table_.data(), n);
        auto& spectrum = level_fft.MutableSpectrum();
        spectrum = base_spectrum;
        for (size_t bin = keep + 1; bin < n / 2; ++bin) {
            spectrum[bin] = {0.0f, 0.0f};
            spectrum[n - bin] = {0.0f, 0.0f};
        }
        // Nyquist bin is real-only content for even tables; drop it —
        // it represents the harmonic exactly at the table's own
        // Nyquist which never survives playback bandlimiting anyway.
        spectrum[n / 2] = {0.0f, 0.0f};

        std::vector<float> level(n, 0.0f);
        if (!level_fft.Inverse(level.data(), n)) break;
        // Normalize: inverse FFT scaling varies by backend; rescale to
        // the base table's peak so waveshape levels stay consistent
        // across mip levels (prevents loudness jumps on mip switches).
        float peak = 1.0e-9f;
        for (float v : level) peak = std::max(peak, std::fabs(v));
        float base_peak = 1.0e-9f;
        for (float v : table_) base_peak = std::max(base_peak, std::fabs(v));
        const float scale = base_peak / peak;
        for (float& v : level) v *= scale;
        mip_levels_.push_back(level);
        if (keep == 2) break;
    }
}

void SynthOscWavetable::BuildBandlimitedTable() {
    // Legacy entry point — mip construction now happens in SetTable.
    if (mip_levels_.empty()) BuildMipChain();
}

float SynthOscWavetable::ReadCubic(const std::vector<float>& table, float pos) {
    const float size = static_cast<float>(table.size());
    const size_t i1 = static_cast<size_t>(pos) % table.size();
    const size_t i0 = (i1 + table.size() - 1) % table.size();
    const size_t i2 = (i1 + 1) % table.size();
    const size_t i3 = (i1 + 2) % table.size();
    const float frac = pos - std::floor(pos);

    const float y0 = table[i0], y1 = table[i1], y2 = table[i2], y3 = table[i3];
    // Catmull-Rom Hermite form.
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    (void)size;
    return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

float SynthOscWavetable::Process(float sample_rate) {
    if (table_.empty() || sample_rate <= 0.0f) {
        return 0.0f;
    }
    sample_rate_ = sample_rate;

    // Mip selection: the highest harmonic in the base table is
    // size/2; at playback frequency f the k-th harmonic sits at k*f.
    // The safe mip level keeps harmonics only up to Nyquist with an
    // octave of margin. octaves_above_safe tells how many mip levels
    // down from base the current frequency requires.
    float mip_fraction = 0.0f;
    if (mip_levels_.size() > 1) {
        // Highest usable harmonic at base level:
        //   maxharm = tablesize/2; aliasing starts when f * maxharm > sr/2
        //   mip level L halves maxharm L times.
        const float base_max_harm = static_cast<float>(table_.size()) / 2.0f;
        const float nyq = sample_rate * 0.5f;
        // Frequency at which the base table starts aliasing:
        const float safe_base = nyq / base_max_harm;
        if (frequency_hz_ > safe_base) {
            mip_fraction = std::log2(frequency_hz_ / safe_base);
        }
    }
    const float max_level = static_cast<float>(mip_levels_.size() - 1);
    mip_fraction = std::clamp(mip_fraction, 0.0f, max_level);
    const size_t level_lo = static_cast<size_t>(mip_fraction);
    const size_t level_hi = std::min(level_lo + 1, mip_levels_.size() - 1);
    const float level_frac = mip_fraction - static_cast<float>(level_lo);

    const float pos = phase_ * static_cast<float>(table_.size());
    // Crossfade adjacent mip levels — the audible step when pitch
    // sweeps across a boundary otherwise reads as a timbre jump.
    float out = ReadCubic(mip_levels_[level_lo], pos);
    if (level_hi != level_lo && level_frac > 0.0f) {
        const float hi = ReadCubic(mip_levels_[level_hi], pos);
        out += (hi - out) * level_frac;
    }

    phase_ += frequency_hz_ / sample_rate;
    if (phase_ >= 1.0f) {
        phase_ -= 1.0f;
    }
    return out;
}

void SynthOscWavetable::Reset() {
    phase_ = 0.0f;
}

}  // namespace XER::Audio::Synth
