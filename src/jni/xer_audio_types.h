#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace XER::AndroidAudio {

struct AudioBuffer {
    int sample_rate = 44100;
    int channels = 1;
    std::vector<float> samples;  // interleaved float PCM, [-1, 1]
    std::string source_format;

    size_t FrameCount() const {
        return channels > 0 ? samples.size() / static_cast<size_t>(channels) : 0;
    }
};

struct AudioProbeReport {
    int sample_rate = 0;
    int channels = 0;
    size_t frames = 0;
    double duration_seconds = 0.0;
    double peak = 0.0;
    double rms = 0.0;
    double estimated_bpm = 0.0;
    double dominant_frequency_hz = 0.0;
    std::vector<float> spectrum_bands;
};

}  // namespace XER::AndroidAudio
