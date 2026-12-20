#include "xer_audio_analyzer.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <numeric>
#include <sstream>
#include <system_error>

#include "audio/dsp_algorithms/dsp_windowing_functions.h"
#include "xer_audio_file.h"

namespace XER::AndroidAudio {
namespace {

constexpr float kPi = 3.14159265358979323846f;

void SetError(std::string* error, const std::string& value) {
    if (error != nullptr) *error = value;
}

std::vector<float> ToMono(const AudioBuffer& audio) {
    const size_t frames = audio.FrameCount();
    std::vector<float> mono(frames, 0.0f);
    for (size_t frame = 0; frame < frames; ++frame) {
        float sum = 0.0f;
        for (int channel = 0; channel < audio.channels; ++channel) {
            sum += audio.samples[frame * static_cast<size_t>(audio.channels) + static_cast<size_t>(channel)];
        }
        mono[frame] = sum / static_cast<float>(std::max(1, audio.channels));
    }
    return mono;
}

void IterativeFft(std::vector<std::complex<float>>* values) {
    const size_t n = values->size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap((*values)[i], (*values)[j]);
    }
    for (size_t length = 2; length <= n; length <<= 1) {
        const float angle = -2.0f * kPi / static_cast<float>(length);
        const std::complex<float> step(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += length) {
            std::complex<float> rotation(1.0f, 0.0f);
            for (size_t j = 0; j < length / 2; ++j) {
                const std::complex<float> even = (*values)[i + j];
                const std::complex<float> odd = (*values)[i + j + length / 2] * rotation;
                (*values)[i + j] = even + odd;
                (*values)[i + j + length / 2] = even - odd;
                rotation *= step;
            }
        }
    }
}

struct SpectrumResult {
    std::vector<float> bands;
    float dominant_frequency_hz = 0.0f;
};

SpectrumResult AnalyzeSpectrum(const std::vector<float>& mono, int sample_rate) {
    constexpr size_t kFftSize = 4096;
    SpectrumResult result;
    if (mono.empty() || sample_rate <= 0) return result;

    std::vector<float> windowed(kFftSize, 0.0f);
    const size_t copy_count = std::min(kFftSize, mono.size());
    const size_t start = mono.size() > copy_count ? (mono.size() - copy_count) / 2 : 0;
    std::copy(mono.begin() + static_cast<std::ptrdiff_t>(start),
              mono.begin() + static_cast<std::ptrdiff_t>(start + copy_count), windowed.begin());

    // Reuse XER DSP window generation rather than introducing a parallel DSP API.
    const std::vector<float> hann = XER::Audio::DSP::WindowingFunctions::GenerateHann(kFftSize);
    XER::Audio::DSP::WindowingFunctions::ApplyWindow(hann, windowed.data(), kFftSize);

    std::vector<std::complex<float>> fft(kFftSize);
    for (size_t index = 0; index < kFftSize; ++index) fft[index] = {windowed[index], 0.0f};
    IterativeFft(&fft);

    static constexpr float kEdges[] = {0.0f, 60.0f, 120.0f, 250.0f, 500.0f,
                                       1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f};
    constexpr size_t kBandCount = sizeof(kEdges) / sizeof(kEdges[0]) - 1;
    result.bands.assign(kBandCount, 0.0f);
    std::vector<size_t> counts(kBandCount, 0);

    float best_magnitude = 0.0f;
    size_t best_bin = 0;
    const float hz_per_bin = static_cast<float>(sample_rate) / static_cast<float>(kFftSize);
    for (size_t bin = 1; bin < kFftSize / 2; ++bin) {
        const float frequency = static_cast<float>(bin) * hz_per_bin;
        const float magnitude = std::abs(fft[bin]) / static_cast<float>(kFftSize / 2);
        if (magnitude > best_magnitude) {
            best_magnitude = magnitude;
            best_bin = bin;
        }
        for (size_t band = 0; band < kBandCount; ++band) {
            if (frequency >= kEdges[band] && frequency < kEdges[band + 1]) {
                result.bands[band] += magnitude;
                ++counts[band];
                break;
            }
        }
    }
    for (size_t band = 0; band < kBandCount; ++band) {
        if (counts[band] != 0) result.bands[band] /= static_cast<float>(counts[band]);
    }
    result.dominant_frequency_hz = static_cast<float>(best_bin) * hz_per_bin;
    return result;
}

double EstimateBpm(const std::vector<float>& mono, int sample_rate) {
    constexpr size_t kWindow = 1024;
    constexpr size_t kHop = 512;
    if (mono.size() < kWindow * 4 || sample_rate <= 0) return 0.0;

    std::vector<float> energy;
    for (size_t offset = 0; offset + kWindow <= mono.size(); offset += kHop) {
        double sum = 0.0;
        for (size_t index = 0; index < kWindow; ++index) {
            const float sample = mono[offset + index];
            sum += static_cast<double>(sample) * sample;
        }
        energy.push_back(static_cast<float>(sum / kWindow));
    }
    if (energy.size() < 16) return 0.0;

    std::vector<float> onset(energy.size(), 0.0f);
    for (size_t index = 1; index < energy.size(); ++index) {
        onset[index] = std::max(0.0f, energy[index] - energy[index - 1]);
    }
    const float mean = std::accumulate(onset.begin(), onset.end(), 0.0f) / static_cast<float>(onset.size());
    if (mean <= 1e-9f) return 0.0;
    for (float& value : onset) value -= mean;

    const double hop_seconds = static_cast<double>(kHop) / sample_rate;
    const size_t min_lag = static_cast<size_t>(std::ceil((60.0 / 220.0) / hop_seconds));
    const size_t max_lag = static_cast<size_t>(std::floor((60.0 / 60.0) / hop_seconds));
    double best_score = 0.0;
    size_t best_lag = 0;
    for (size_t lag = min_lag; lag <= max_lag && lag < onset.size() / 2; ++lag) {
        double score = 0.0;
        for (size_t index = lag; index < onset.size(); ++index) {
            score += static_cast<double>(onset[index]) * onset[index - lag];
        }
        if (score > best_score) {
            best_score = score;
            best_lag = lag;
        }
    }
    if (best_lag == 0) return 0.0;
    return 60.0 / (static_cast<double>(best_lag) * hop_seconds);
}

}  // namespace

bool AnalyzeAudioBuffer(const AudioBuffer& audio, AudioProbeReport* report, std::string* error) {
    if (report == nullptr || audio.samples.empty() || audio.channels <= 0 || audio.sample_rate <= 0 ||
        audio.samples.size() % audio.channels != 0 ||
        !std::all_of(audio.samples.begin(), audio.samples.end(), [](float x) { return std::isfinite(x); })) {
        SetError(error, "invalid audio buffer for analysis");
        return false;
    }

    const size_t frames = audio.FrameCount();
    report->sample_rate = audio.sample_rate;
    report->channels = audio.channels;
    report->frames = frames;
    report->duration_seconds = static_cast<double>(frames) / audio.sample_rate;

    double square_sum = 0.0;
    float peak = 0.0f;
    for (const float sample : audio.samples) {
        peak = std::max(peak, std::abs(sample));
        square_sum += static_cast<double>(sample) * sample;
    }
    report->peak = peak;
    report->rms = std::sqrt(square_sum / static_cast<double>(audio.samples.size()));

    const std::vector<float> mono = ToMono(audio);
    report->estimated_bpm = EstimateBpm(mono, audio.sample_rate);
    const SpectrumResult spectrum = AnalyzeSpectrum(mono, audio.sample_rate);
    report->spectrum_bands = spectrum.bands;
    report->dominant_frequency_hz = spectrum.dominant_frequency_hz;
    if (error) error->clear();
    return true;
}

bool AnalyzeAudioFile(const std::string& path, AudioProbeReport* report, std::string* error) {
    AudioBuffer audio;
    if (!LoadAudioFile(path, &audio, error)) {
        return false;
    }
    return AnalyzeAudioBuffer(audio, report, error);
}

std::string FormatProbeReport(const std::string& path, const AudioProbeReport& report) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(2);
    out << "File: " << path << "\n";
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (!ec) out << "Size: " << size << " bytes\n";
    out << "Sample rate: " << report.sample_rate << " Hz\n";
    out << "Channels: " << report.channels << "\n";
    out << "Frames: " << report.frames << "\n";
    out << "Duration: " << report.duration_seconds << " s\n";
    out << "Peak: " << report.peak << " (" << (20.0 * std::log10(std::max(1e-9, report.peak))) << " dBFS)\n";
    out << "RMS: " << report.rms << " (" << (20.0 * std::log10(std::max(1e-9, report.rms))) << " dBFS)\n";
    out << "Estimated BPM: " << report.estimated_bpm << "\n";
    out << "Dominant frequency: " << report.dominant_frequency_hz << " Hz\n";
    static const char* kLabels[] = {"0-60", "60-120", "120-250", "250-500", "500-1k",
                                    "1k-2k", "2k-4k", "4k-8k", "8k-16k"};
    out << "Spectrum bands (average magnitude):\n";
    for (size_t index = 0; index < report.spectrum_bands.size() && index < 9; ++index) {
        out << "  " << kLabels[index] << " Hz: " << report.spectrum_bands[index] << "\n";
    }
    return out.str();
}

}  // namespace XER::AndroidAudio
