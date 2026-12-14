#include "audio_pitch_detector.h"

#include <cmath>
#include <algorithm>
#include <map>

namespace XER::Audio::AnalysisAI {

const float A4_FREQUENCY = 440.0f;

AudioPitchDetector::AudioPitchDetector(int sample_rate)
    : sample_rate_(sample_rate), last_confidence_(0.0f),
      autocorr_buffer_(sample_rate / 2) {}

AudioPitchDetector::~AudioPitchDetector() {}

PitchInfo AudioPitchDetector::DetectPitch(const float* audio, size_t frame_count) {
    PitchInfo info{0.0f, 0.0f, 0};

    // GetFundamentalFrequency (MPM) writes last_confidence_ with the
    // NSDF clarity of the chosen peak — a genuine periodicity measure,
    // unlike a raw signal RMS which says nothing about pitch.
    info.frequency = GetFundamentalFrequency(audio, frame_count);
    info.confidence = last_confidence_;

    if (info.frequency > 0) {
        info.semitone_offset = static_cast<int>(
            12.0f * std::log2(info.frequency / A4_FREQUENCY) + 0.5f);
    }

    return info;
}

bool AudioPitchDetector::IsPitched(const float* audio, size_t frame_count) const {
    (void)audio;
    (void)frame_count;
    return GetConfidence() > 0.5f;
}

float AudioPitchDetector::GetFundamentalFrequency(const float* audio, size_t frame_count) {
    // McLeod Pitch Method (MPM, Philip McLeod & Geoff Wyvill 2005) —
    // the normalized square difference function (NSDF) variant of
    // autocorrelation. Two properties make it the practical default
    // over naive autocorrelation: the NSDF is normalized per lag, so
    // the peak picker can apply an absolute clarity threshold without
    // level dependence, and the highest qualifying peak is chosen
    // rather than the first, which suppresses the sub-octave errors
    // naive autocorrelation makes on rich harmonic material. Parabolic
    // interpolation around the chosen peak recovers the fractional
    // period — integer-lag resolution is cents-scale error on musical
    // pitches.
    //
    // Practical limits per the literature: unreliable below ~80 Hz at
    // short window lengths (need 2+ periods in the window) and above
    // ~1-2 kHz where harmonics dominate the waveform.
    if (audio == nullptr || frame_count < 32) return 0.0f;

    const size_t max_lag = std::min(frame_count / 2, autocorr_buffer_.size());
    if (max_lag < 8) return 0.0f;

    // NSDF:  n(tau) = 2*sum(x[i]*x[i+tau]) / sum(x[i]^2 + x[i+tau]^2)
    // computed via the autocorrelation r(tau) and the energy term.
    nsdf_buffer_.assign(max_lag, 0.0f);
    for (size_t lag = 0; lag < max_lag; ++lag) {
        float acf = 0.0f;
        float divisor = 0.0f;
        const size_t n = frame_count - lag;
        for (size_t i = 0; i < n; ++i) {
            const float a = audio[i];
            const float b = audio[i + lag];
            acf += a * b;
            divisor += a * a + b * b;
        }
        nsdf_buffer_[lag] = divisor > 1.0e-12f ? 2.0f * acf / divisor : 0.0f;
    }

    // Peak picking: collect local maxima above zero crossing, then
    // choose the highest peak whose clarity exceeds kClarityThreshold
    // times the global maximum. Taking the FIRST qualifying peak above
    // the threshold (not the global max) is the MPM octave-correctness
    // rule: the true period is the shortest lag with high clarity.
    constexpr float kClarityThreshold = 0.8f;
    float global_max = 0.0f;
    for (size_t lag = 2; lag + 1 < max_lag; ++lag) {
        if (nsdf_buffer_[lag] > nsdf_buffer_[lag - 1] &&
            nsdf_buffer_[lag] >= nsdf_buffer_[lag + 1] &&
            nsdf_buffer_[lag] > global_max) {
            global_max = nsdf_buffer_[lag];
        }
    }
    if (global_max < 0.3f) return 0.0f;  // no periodic structure

    const float threshold = global_max * kClarityThreshold;
    size_t chosen = 0;
    bool rising = false;
    for (size_t lag = 2; lag + 1 < max_lag; ++lag) {
        if (!rising && nsdf_buffer_[lag] > 0.0f &&
            nsdf_buffer_[lag - 1] <= 0.0f) {
            rising = true;  // start of a positive lobe
        }
        if (rising && nsdf_buffer_[lag] >= threshold &&
            nsdf_buffer_[lag] >= nsdf_buffer_[lag - 1] &&
            nsdf_buffer_[lag] >= nsdf_buffer_[lag + 1]) {
            chosen = lag;
            break;
        }
    }
    if (chosen == 0) return 0.0f;

    // Parabolic interpolation of the NSDF peak for fractional period.
    const float y0 = nsdf_buffer_[chosen - 1];
    const float y1 = nsdf_buffer_[chosen];
    const float y2 = nsdf_buffer_[chosen + 1];
    const float denom = y0 - 2.0f * y1 + y2;
    float period = static_cast<float>(chosen);
    if (std::fabs(denom) > 1.0e-9f) {
        period += 0.5f * (y0 - y2) / denom;
    }
    if (period < 1.0f) return 0.0f;

    const float freq = sample_rate_ / period;
    // Sanity band: pitch trackers outside 40-2000 Hz are almost always
    // detector artifacts on music/speech material.
    if (freq < 40.0f || freq > 2000.0f) return 0.0f;

    // Store clarity of the chosen peak as the detection confidence.
    last_confidence_ = std::clamp(y1, 0.0f, 1.0f);
    return freq;
}

std::vector<float> AudioPitchDetector::GetHarmonics(const float* audio, size_t frame_count) const {
    // Harmonic amplitudes measured at integer multiples of the MPM
    // fundamental: project the signal onto sine/cosine pairs at each
    // harmonic frequency (a single-bin Fourier measurement) — cheap,
    // windowless and adequate for harmonic-strength reporting.
    std::vector<float> harmonics(5, 0.0f);
    if (audio == nullptr || frame_count < 32) return harmonics;

    // The detector method is logically const but the MPM path uses
    // mutable scratch — run the estimation on a scratch copy.
    AudioPitchDetector scratch(sample_rate_);
    const float fundamental = scratch.GetFundamentalFrequency(audio, frame_count);
    if (fundamental <= 0.0f) return harmonics;

    for (int h = 0; h < 5; ++h) {
        const float hz = fundamental * static_cast<float>(h + 1);
        if (hz >= sample_rate_ * 0.45f) break;
        const double omega = 2.0 * 3.14159265358979323846 * hz / sample_rate_;
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < frame_count; ++i) {
            re += audio[i] * std::cos(omega * static_cast<double>(i));
            im += audio[i] * std::sin(omega * static_cast<double>(i));
        }
        harmonics[h] = static_cast<float>(2.0 * std::sqrt(re * re + im * im) /
                                          static_cast<double>(frame_count));
    }
    return harmonics;
}

std::string AudioPitchDetector::FrequencyToNote(float frequency) const {
    if (frequency <= 0) return "Unknown";
    
    float semitones = 12.0f * std::log2(frequency / A4_FREQUENCY);
    int note_index = static_cast<int>(semitones + 0.5f) + 57;  // A4 = 57
    
    static const std::vector<std::string> notes{
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    
    int octave = note_index / 12;
    int note = note_index % 12;
    
    return notes[note] + std::to_string(octave);
}

float AudioPitchDetector::NoteToFrequency(const std::string& note) {
    static const std::map<std::string, float> note_map{
        {"C4", 261.63f}, {"D4", 293.66f}, {"E4", 329.63f}, {"F4", 349.23f},
        {"G4", 392.00f}, {"A4", 440.00f}, {"B4", 493.88f}, {"C5", 523.25f}
    };
    
    auto it = note_map.find(note);
    return (it != note_map.end()) ? it->second : 0.0f;
}

float AudioPitchDetector::AutocorrelationPeak(const float* audio, size_t frame_count) const {
    float norm = 0.0f;
    
    for (size_t i = 0; i < frame_count; ++i) {
        norm += audio[i] * audio[i];
    }
    
    if (norm < 1e-12f) return 0.0f;
    
    return std::sqrt(norm / frame_count);
}

}  // namespace XER::Audio::AnalysisAI
