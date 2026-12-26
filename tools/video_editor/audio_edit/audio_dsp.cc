#include "audio_edit/audio_dsp.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>

#include "audio/analysis_ai/anal_loudness_meter_lufs.h"
#include "audio/audio_core/audio_sample_rate_converter.h"
#include "audio/dsp_algorithms/dsp_fft_engine.h"
#include "audio/dsp_algorithms/dsp_phase_vocoder.h"
#include "plugin_host.h"

namespace XER::VideoEditor::AudioEdit {
namespace {

using XER::Audio::AnalysisAI::LoudnessMeterLUFS;
using XER::Audio::DSP::FFTEngine;

constexpr double kPi = std::numbers::pi;

bool Fail(std::string* error, const char* text) {
    if (error != nullptr) *error = text;
    return false;
}

std::vector<float> HannWindow(int size) {
    std::vector<float> w(static_cast<std::size_t>(size));
    for (int i = 0; i < size; ++i) {
        w[static_cast<std::size_t>(i)] =
            static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * i / size));
    }
    return w;
}

std::vector<float> Interleave(const Pcm& pcm) {
    const std::size_t ch = pcm.ch.size();
    const std::size_t frames = static_cast<std::size_t>(pcm.Frames());
    std::vector<float> out(frames * ch);
    for (std::size_t c = 0; c < ch; ++c) {
        for (std::size_t i = 0; i < frames; ++i) {
            out[i * ch + c] = pcm.ch[c][i];
        }
    }
    return out;
}

void Deinterleave(const std::vector<float>& in, Pcm& pcm) {
    const std::size_t ch = pcm.ch.size();
    for (std::size_t c = 0; c < ch; ++c) {
        for (std::size_t i = 0; i < pcm.ch[c].size(); ++i) {
            pcm.ch[c][i] = in[i * ch + c];
        }
    }
}

// Overlap-add STFT with a periodic Hann pair at 75 % overlap; `edit` gets
// the positive-frequency bins of each frame. The signal is padded by one
// window on both sides so the edges reconstruct exactly too.
template <typename EditFn>
void StftProcess(std::vector<float>& lane, int fft, EditFn&& edit) {
    const int hop = fft / 4;
    const std::vector<float> window = HannWindow(fft);
    std::vector<float> padded(lane.size() +
                                  static_cast<std::size_t>(fft) * 2,
                              0.0f);
    std::copy(lane.begin(), lane.end(), padded.begin() + fft);
    std::vector<float> out(padded.size(), 0.0f);
    std::vector<float> norm(padded.size(), 0.0f);
    std::vector<float> frame(static_cast<std::size_t>(fft));
    FFTEngine engine(static_cast<std::size_t>(fft));
    for (std::size_t pos = 0;
         pos + static_cast<std::size_t>(fft) <= padded.size();
         pos += static_cast<std::size_t>(hop)) {
        for (std::size_t i = 0; i < frame.size(); ++i) {
            frame[i] = padded[pos + i] * window[i];
        }
        engine.Forward(frame.data(), frame.size());
        auto& bins = engine.MutableSpectrum();
        edit(bins);
        for (int k = fft / 2 + 1; k < fft; ++k) {
            bins[static_cast<std::size_t>(k)] =
                std::conj(bins[static_cast<std::size_t>(fft - k)]);
        }
        engine.Inverse(frame.data(), frame.size());
        for (std::size_t i = 0; i < frame.size(); ++i) {
            out[pos + i] += frame[i] * window[i];
            norm[pos + i] += window[i] * window[i];
        }
    }
    for (std::size_t i = 0; i < lane.size(); ++i) {
        const std::size_t at = i + static_cast<std::size_t>(fft);
        lane[i] = norm[at] > 1e-6f ? out[at] / norm[at] : 0.0f;
    }
}

bool ResampleLane(std::vector<float>& lane, int from, int to) {
    using namespace XER::Audio::Core;
    if (from == to || lane.empty()) return true;
    AudioSampleRateConverter converter(ResampleQuality::HIGH);
    if (!converter.Initialize(from, to)) return false;
    const std::size_t want = static_cast<std::size_t>(std::llround(
        static_cast<double>(lane.size()) * to / from));
    std::vector<float> out(want + 64, 0.0f);
    std::size_t produced = 0;
    if (!converter.Convert(lane.data(), lane.size(), out.data(),
                           produced)) {
        return false;
    }
    out.resize(want, 0.0f);
    lane = std::move(out);
    return true;
}

double TruePeakLinear(const Pcm& pcm) {
    LoudnessMeterLUFS meter;
    meter.SetFormat(pcm.sample_rate, pcm.Channels());
    const std::vector<float> pcm_i = Interleave(pcm);
    meter.ProcessBlock(pcm_i.data(),
                       static_cast<std::size_t>(pcm.Frames()),
                       pcm.Channels());
    return std::max(SamplePeak(pcm), DbToLinear(meter.GetTruePeakDBFS()));
}

}  // namespace

double DbToLinear(double db) { return std::pow(10.0, db / 20.0); }

double LinearToDb(double linear) {
    return linear > 6.3e-8 ? 20.0 * std::log10(linear) : -144.0;
}

void Gain(Pcm& pcm, double db) {
    const float g = static_cast<float>(DbToLinear(db));
    for (auto& lane : pcm.ch) {
        for (float& v : lane) v *= g;
    }
}

double SamplePeak(const Pcm& pcm) {
    float peak = 0.0f;
    for (const auto& lane : pcm.ch) {
        for (const float v : lane) peak = std::max(peak, std::abs(v));
    }
    return peak;
}

bool NormalizePeak(Pcm& pcm, double target_db) {
    const double peak = SamplePeak(pcm);
    if (peak <= 1e-9) return false;
    Gain(pcm, target_db - LinearToDb(peak));
    return true;
}

bool NormalizeLoudness(Pcm& pcm, double target_lufs, double ceiling_db,
                       double* applied_db) {
    const LevelStats stats = Measure(pcm);
    if (stats.integrated_lufs <= -69.9) return false;
    const double db = std::min(target_lufs - stats.integrated_lufs,
                               ceiling_db - stats.true_peak_db);
    Gain(pcm, db);
    if (applied_db != nullptr) *applied_db = db;
    return true;
}

void Fade(Pcm& pcm, bool fade_in, FadeShape shape) {
    const std::int64_t n = pcm.Frames();
    for (std::int64_t i = 0; i < n; ++i) {
        const double t =
            n > 1 ? static_cast<double>(fade_in ? i : n - 1 - i) / (n - 1)
                  : 1.0;
        double g = t;
        switch (shape) {
            case FadeShape::Linear: break;
            case FadeShape::EqualPower: g = std::sin(t * kPi / 2.0); break;
            case FadeShape::SCurve: g = t * t * (3.0 - 2.0 * t); break;
            case FadeShape::Exponential:
                g = (std::exp(4.0 * t) - 1.0) / (std::exp(4.0) - 1.0);
                break;
        }
        for (auto& lane : pcm.ch) {
            lane[static_cast<std::size_t>(i)] *= static_cast<float>(g);
        }
    }
}

void Reverse(Pcm& pcm) {
    for (auto& lane : pcm.ch) std::reverse(lane.begin(), lane.end());
}

void InvertPhase(Pcm& pcm) {
    for (auto& lane : pcm.ch) {
        for (float& v : lane) v = -v;
    }
}

void RemoveDc(Pcm& pcm) {
    for (auto& lane : pcm.ch) {
        if (lane.empty()) continue;
        double sum = 0.0;
        for (const float v : lane) sum += v;
        const float dc =
            static_cast<float>(sum / static_cast<double>(lane.size()));
        for (float& v : lane) v -= dc;
    }
}

void SwapChannels(Pcm& pcm) {
    if (pcm.Channels() >= 2) std::swap(pcm.ch[0], pcm.ch[1]);
}

void SetChannelCount(Pcm& pcm, int channels) {
    channels = std::max(1, channels);
    if (pcm.Channels() == channels || pcm.ch.empty()) return;
    if (channels == 1) {
        const float scale = 1.0f / static_cast<float>(pcm.ch.size());
        for (std::size_t c = 1; c < pcm.ch.size(); ++c) {
            for (std::size_t i = 0; i < pcm.ch[0].size(); ++i) {
                pcm.ch[0][i] += pcm.ch[c][i];
            }
        }
        for (float& v : pcm.ch[0]) v *= scale;
        pcm.ch.resize(1);
        return;
    }
    while (pcm.Channels() < channels) {
        std::vector<float> copy = pcm.ch.front();
        pcm.ch.push_back(std::move(copy));
    }
    pcm.ch.resize(static_cast<std::size_t>(channels));
}

bool Resample(Pcm& pcm, int target_rate, std::string* error) {
    if (target_rate < 4000 || target_rate > 768000 || pcm.sample_rate <= 0) {
        return Fail(error, "unsupported sample rate");
    }
    for (auto& lane : pcm.ch) {
        if (!ResampleLane(lane, pcm.sample_rate, target_rate)) {
            return Fail(error, "sample-rate conversion failed");
        }
    }
    pcm.sample_rate = target_rate;
    return true;
}

bool TimeStretch(Pcm& pcm, double factor, std::string* error) {
    if (!(factor >= 0.25 && factor <= 8.0)) {
        return Fail(error, "stretch factor must be between 0.25 and 8");
    }
    constexpr int kFft = 2048;
    const std::size_t frames = static_cast<std::size_t>(pcm.Frames());
    if (frames == 0) return Fail(error, "nothing to stretch");
    const std::size_t want = static_cast<std::size_t>(
        std::llround(static_cast<double>(frames) * factor));
    for (auto& lane : pcm.ch) {
        // Edge padding gives the first and last windows full overlap.
        std::vector<float> in(frames + kFft * 2, 0.0f);
        std::copy(lane.begin(), lane.end(), in.begin() + kFft);
        XER::Audio::DSP::PhaseVocoder vocoder;
        if (!vocoder.Initialize(static_cast<float>(pcm.sample_rate), kFft)) {
            return Fail(error, "time stretch init failed");
        }
        const float f = static_cast<float>(factor);
        std::vector<float> out(vocoder.OutputLengthFor(in.size(), f), 0.0f);
        if (!vocoder.Process(in.data(), in.size(), f, out.data())) {
            return Fail(error, "time stretch failed");
        }
        const std::size_t skip =
            static_cast<std::size_t>(std::llround(kFft * factor));
        std::vector<float> body(want, 0.0f);
        for (std::size_t i = 0; i < want && skip + i < out.size(); ++i) {
            body[i] = out[skip + i];
        }
        lane = std::move(body);
    }
    return true;
}

bool PitchShift(Pcm& pcm, double semitones, std::string* error) {
    if (!(std::abs(semitones) <= 24.0)) {
        return Fail(error, "pitch shift must be within 24 semitones");
    }
    if (semitones == 0.0) return true;
    const std::size_t frames = static_cast<std::size_t>(pcm.Frames());
    const double ratio = std::pow(2.0, semitones / 12.0);
    if (!TimeStretch(pcm, ratio, error)) return false;
    // Reading the stretched signal faster by the same ratio raises the
    // pitch and restores the duration.
    constexpr int kBaseRate = 48000;
    const int from = static_cast<int>(std::lround(kBaseRate * ratio));
    for (auto& lane : pcm.ch) {
        if (!ResampleLane(lane, from, kBaseRate)) {
            return Fail(error, "pitch shift resampling failed");
        }
        lane.resize(frames, 0.0f);
    }
    return true;
}

bool LearnNoise(const Pcm& noise, NoiseProfile* out, std::string* error) {
    if (out == nullptr || noise.Frames() < kNoiseFft) {
        return Fail(error, "select at least 2048 samples of noise");
    }
    const std::vector<float> window = HannWindow(kNoiseFft);
    std::vector<double> sum(kNoiseFft / 2 + 1, 0.0);
    std::vector<float> frame(kNoiseFft);
    FFTEngine engine(kNoiseFft);
    std::size_t count = 0;
    for (const auto& lane : noise.ch) {
        for (std::size_t pos = 0; pos + kNoiseFft <= lane.size();
             pos += kNoiseFft / 4) {
            for (std::size_t i = 0; i < frame.size(); ++i) {
                frame[i] = lane[pos + i] * window[i];
            }
            engine.Forward(frame.data(), frame.size());
            for (std::size_t k = 0; k < sum.size(); ++k) {
                sum[k] += std::norm(engine.GetSpectrum()[k]);
            }
            ++count;
        }
    }
    out->sample_rate = noise.sample_rate;
    out->floor.resize(sum.size());
    for (std::size_t k = 0; k < sum.size(); ++k) {
        out->floor[k] = static_cast<float>(
            std::sqrt(sum[k] / static_cast<double>(count)));
    }
    return true;
}

bool ReduceNoise(Pcm& pcm, const NoiseProfile& profile, double amount,
                 double reduction_db, std::string* error) {
    if (profile.Empty()) return Fail(error, "learn a noise profile first");
    if (profile.sample_rate != pcm.sample_rate) {
        return Fail(error, "the noise profile has another sample rate");
    }
    amount = std::clamp(amount, 0.0, 1.0);
    const float floor_gain =
        static_cast<float>(DbToLinear(-std::abs(reduction_db)));
    const std::size_t bins_n = profile.floor.size();
    for (auto& lane : pcm.ch) {
        std::vector<float> held(bins_n, 1.0f);
        std::vector<float> gain(bins_n, 1.0f);
        StftProcess(lane, kNoiseFft, [&](std::vector<FFTEngine::Complex>&
                                             bins) {
            for (std::size_t k = 0; k < bins_n; ++k) {
                // Wiener gain with 2x noise over-subtraction.
                const float power = std::norm(bins[k]);
                const float noise =
                    2.0f * profile.floor[k] * profile.floor[k];
                gain[k] = std::max(
                    floor_gain,
                    power > 0.0f ? std::max(0.0f, 1.0f - noise / power)
                                 : 0.0f);
            }
            for (std::size_t k = 0; k < bins_n; ++k) {
                // Averaging neighbours and releasing slowly suppresses the
                // isolated surviving bins heard as musical noise.
                const float a = gain[k > 0 ? k - 1 : k];
                const float b = gain[std::min(k + 1, bins_n - 1)];
                const float smooth = (a + 2.0f * gain[k] + b) * 0.25f;
                held[k] = std::max(smooth, held[k] * 0.7f);
                bins[k] *= static_cast<float>(
                    1.0 - amount * (1.0 - std::min(1.0f, held[k])));
            }
        });
    }
    return true;
}

int RemoveClicks(Pcm& pcm, double sensitivity) {
    const double threshold =
        22.0 - 16.0 * std::clamp(sensitivity, 0.0, 1.0);
    int fixed = 0;
    for (auto& lane : pcm.ch) {
        const std::int64_t n = static_cast<std::int64_t>(lane.size());
        if (n < 64) continue;
        // A click is a jump in the second difference far above the local
        // average, which a tone or a drum hit does not produce.
        std::vector<float> d2(static_cast<std::size_t>(n), 0.0f);
        for (std::int64_t i = 1; i + 1 < n; ++i) {
            const std::size_t s = static_cast<std::size_t>(i);
            d2[s] = std::abs(lane[s - 1] - 2.0f * lane[s] + lane[s + 1]);
        }
        double average = 0.0;
        for (std::int64_t i = 0; i < std::min<std::int64_t>(n, 512); ++i) {
            average += d2[static_cast<std::size_t>(i)] / 512.0;
        }
        for (std::int64_t i = 2; i + 2 < n; ++i) {
            const double v = d2[static_cast<std::size_t>(i)];
            if (v < 0.02 || v < threshold * average) {
                average += (v - average) / 512.0;
                continue;
            }
            std::int64_t last = i;
            const std::int64_t limit = std::min(n - 3, i + 48);
            for (std::int64_t k = i + 1; k <= limit; ++k) {
                if (d2[static_cast<std::size_t>(k)] > threshold * average) {
                    last = k;
                }
            }
            const std::int64_t a = std::max<std::int64_t>(1, i - 2);
            const std::int64_t b = std::min(n - 2, last + 2);
            const auto at = [&lane](std::int64_t p) {
                return static_cast<double>(
                    lane[static_cast<std::size_t>(p)]);
            };
            const double span = static_cast<double>(b - a);
            const double m0 = (at(a) - at(a - 1)) * span;
            const double m1 = (at(b + 1) - at(b)) * span;
            const double p0 = at(a), p1 = at(b);
            for (std::int64_t k = a + 1; k < b; ++k) {
                const double t = static_cast<double>(k - a) / span;
                const double t2 = t * t, t3 = t2 * t;
                lane[static_cast<std::size_t>(k)] = static_cast<float>(
                    (2 * t3 - 3 * t2 + 1) * p0 + (t3 - 2 * t2 + t) * m0 +
                    (3 * t2 - 2 * t3) * p1 + (t3 - t2) * m1);
            }
            ++fixed;
            i = b;
        }
    }
    return fixed;
}

std::vector<Range> FindSilence(const Pcm& pcm, double threshold_db,
                               double min_silence) {
    std::vector<Range> out;
    const float threshold = static_cast<float>(DbToLinear(threshold_db));
    const std::int64_t n = pcm.Frames();
    const std::int64_t need = std::max<std::int64_t>(
        1, std::llround(min_silence * pcm.sample_rate));
    std::int64_t begin = -1;
    for (std::int64_t i = 0; i <= n; ++i) {
        bool quiet = i < n;
        for (std::size_t c = 0; quiet && c < pcm.ch.size(); ++c) {
            quiet = std::abs(pcm.ch[c][static_cast<std::size_t>(i)]) <
                    threshold;
        }
        if (quiet && begin < 0) begin = i;
        if (!quiet && begin >= 0) {
            if (i - begin >= need) out.push_back({begin, i});
            begin = -1;
        }
    }
    return out;
}

std::int64_t TruncateSilence(Pcm& pcm, double threshold_db,
                             double min_silence, double keep_seconds) {
    const std::int64_t keep = std::max<std::int64_t>(
        0, std::llround(keep_seconds * pcm.sample_rate));
    std::int64_t removed = 0;
    const std::vector<Range> spans =
        FindSilence(pcm, threshold_db, min_silence);
    for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
        const std::int64_t cut = it->Length() - keep;
        if (cut <= 0) continue;
        const std::int64_t from = it->begin + keep / 2;
        for (auto& lane : pcm.ch) {
            lane.erase(lane.begin() + from, lane.begin() + from + cut);
        }
        removed += cut;
    }
    return removed;
}

Pcm GenerateTone(int rate, int channels, double seconds, Waveform wave,
                 double hz, double level_db) {
    Pcm out = Pcm::Silence(rate, 1, std::llround(seconds * rate));
    const double level = DbToLinear(level_db);
    std::uint32_t rng = 0x9E3779B9u;
    const auto noise = [&rng] {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<double>(rng) / 2147483648.0 - 1.0;
    };
    double pink[3] = {0.0, 0.0, 0.0};
    double phase = 0.0;
    for (float& s : out.ch[0]) {
        double v = 0.0;
        switch (wave) {
            case Waveform::Sine: v = std::sin(2.0 * kPi * phase); break;
            case Waveform::Square: v = phase < 0.5 ? 1.0 : -1.0; break;
            case Waveform::Saw: v = 2.0 * phase - 1.0; break;
            case Waveform::Triangle:
                v = 1.0 - 4.0 * std::abs(phase - 0.5);
                break;
            case Waveform::WhiteNoise: v = noise(); break;
            case Waveform::PinkNoise: {
                // Paul Kellet's economy filter, -3 dB per octave.
                const double w = noise();
                pink[0] = 0.99765 * pink[0] + w * 0.0990460;
                pink[1] = 0.96300 * pink[1] + w * 0.2965164;
                pink[2] = 0.57000 * pink[2] + w * 1.0526913;
                v = (pink[0] + pink[1] + pink[2] + w * 0.1848) * 0.25;
                break;
            }
        }
        s = static_cast<float>(v * level);
        phase += hz / rate;
        phase -= std::floor(phase);
    }
    SetChannelCount(out, channels);
    return out;
}

bool ApplyRegistryFx(Pcm& pcm, const std::string& id,
                     const std::vector<float>& params, std::string* error) {
    const PluginDesc* desc = PluginHost::ForEffectType(id);
    if (desc == nullptr || desc->audio_fn == nullptr) {
        return Fail(error, "unknown audio effect");
    }
    std::vector<float> samples = Interleave(pcm);
    if (!PluginHost::ApplyAudio(*desc, samples.data(),
                                static_cast<int>(pcm.Frames()),
                                pcm.Channels(), pcm.sample_rate, params)) {
        return Fail(error, "the effect failed to process this audio");
    }
    Deinterleave(samples, pcm);
    return true;
}

LevelStats Measure(const Pcm& pcm) {
    LevelStats stats;
    const std::int64_t frames = pcm.Frames();
    if (frames == 0) return stats;
    double sum = 0.0, squares = 0.0;
    for (const auto& lane : pcm.ch) {
        for (const float v : lane) {
            sum += v;
            squares += static_cast<double>(v) * v;
            if (std::abs(v) >= 0.99997f) ++stats.clipped_samples;
        }
    }
    const double count =
        static_cast<double>(frames) * static_cast<double>(pcm.ch.size());
    stats.dc_offset = sum / count;
    stats.rms_db = LinearToDb(std::sqrt(squares / count));
    stats.sample_peak_db = LinearToDb(SamplePeak(pcm));

    LoudnessMeterLUFS meter;
    meter.SetFormat(pcm.sample_rate, pcm.Channels());
    const std::vector<float> samples = Interleave(pcm);
    const std::int64_t block = std::max(1, pcm.sample_rate / 10);
    for (std::int64_t pos = 0; pos < frames; pos += block) {
        const std::int64_t n = std::min(block, frames - pos);
        meter.ProcessBlock(samples.data() + pos * pcm.Channels(),
                           static_cast<std::size_t>(n), pcm.Channels());
        stats.momentary_lufs =
            std::max(stats.momentary_lufs, meter.GetMomentaryLUFS());
        stats.short_term_lufs =
            std::max(stats.short_term_lufs, meter.GetShortTermLUFS());
    }
    stats.integrated_lufs = std::max(-70.0, meter.GetIntegratedLUFS());
    stats.true_peak_db = LinearToDb(TruePeakLinear(pcm));
    return stats;
}

std::vector<float> AverageSpectrum(const Pcm& pcm, int fft_size) {
    std::vector<float> out(static_cast<std::size_t>(fft_size / 2 + 1),
                           -144.0f);
    const std::int64_t n = pcm.Frames();
    if (n == 0) return out;
    const std::vector<float> window = HannWindow(fft_size);
    std::vector<double> power(out.size(), 0.0);
    std::vector<float> frame(static_cast<std::size_t>(fft_size));
    FFTEngine engine(static_cast<std::size_t>(fft_size));
    // At most 256 windows, spread evenly, keep long files interactive.
    const std::int64_t last = std::max<std::int64_t>(0, n - fft_size);
    const std::int64_t step =
        std::max<std::int64_t>(fft_size / 2, last / 256 + 1);
    std::size_t count = 0;
    for (std::int64_t pos = 0; pos <= last; pos += step) {
        for (int i = 0; i < fft_size; ++i) {
            float v = 0.0f;
            if (pos + i < n) {
                for (const auto& lane : pcm.ch) {
                    v += lane[static_cast<std::size_t>(pos + i)];
                }
            }
            frame[static_cast<std::size_t>(i)] =
                v / static_cast<float>(pcm.ch.size()) *
                window[static_cast<std::size_t>(i)];
        }
        engine.Forward(frame.data(), frame.size());
        for (std::size_t k = 0; k < power.size(); ++k) {
            power[k] += std::norm(engine.GetSpectrum()[k]);
        }
        ++count;
    }
    // A full-scale sine peaks at N/4 through a Hann window -> 0 dBFS.
    const double full = fft_size / 4.0;
    for (std::size_t k = 0; k < out.size(); ++k) {
        out[k] = static_cast<float>(LinearToDb(
            std::sqrt(power[k] / static_cast<double>(count)) / full));
    }
    return out;
}

Spectrogram ComputeSpectrogram(const Pcm& pcm, Range range, int columns,
                               int fft_size) {
    Spectrogram out;
    out.columns = std::max(0, columns);
    out.bins = fft_size / 2 + 1;
    out.sample_rate = pcm.sample_rate;
    out.db.assign(static_cast<std::size_t>(out.columns) * out.bins,
                  -144.0f);
    const std::int64_t n = pcm.Frames();
    if (n == 0 || range.Empty() || out.columns == 0) return out;
    const std::vector<float> window = HannWindow(fft_size);
    std::vector<float> frame(static_cast<std::size_t>(fft_size));
    FFTEngine engine(static_cast<std::size_t>(fft_size));
    const double per_column =
        static_cast<double>(range.Length()) / out.columns;
    const double full = fft_size / 4.0;
    for (int col = 0; col < out.columns; ++col) {
        const std::int64_t first =
            range.begin +
            static_cast<std::int64_t>((col + 0.5) * per_column) -
            fft_size / 2;
        for (int i = 0; i < fft_size; ++i) {
            const std::int64_t p = first + i;
            float v = 0.0f;
            if (p >= 0 && p < n) {
                for (const auto& lane : pcm.ch) {
                    v += lane[static_cast<std::size_t>(p)];
                }
                v /= static_cast<float>(pcm.ch.size());
            }
            frame[static_cast<std::size_t>(i)] =
                v * window[static_cast<std::size_t>(i)];
        }
        engine.Forward(frame.data(), frame.size());
        float* row = out.db.data() + static_cast<std::size_t>(col) * out.bins;
        for (int k = 0; k < out.bins; ++k) {
            row[k] = static_cast<float>(LinearToDb(
                std::abs(engine.GetSpectrum()[static_cast<std::size_t>(k)]) /
                full));
        }
    }
    return out;
}

}  // namespace XER::VideoEditor::AudioEdit
