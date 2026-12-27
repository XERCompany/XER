#include "media/audio/audio_output_resampler.h"

#include <cstring>
#include <climits>

namespace XER::Media {

AudioOutputResampler::AudioOutputResampler(const AudioParameters& from,
                                           const AudioParameters& to)
    : from_(from), to_(to) {}

int AudioOutputResampler::Resample(const std::uint8_t* src, int frames_in,
                                   std::vector<std::uint8_t>* out) {
    if (!src || !out || frames_in <= 0 || !from_.IsValid() || !to_.IsValid() ||
        from_.channel_layout != to_.channel_layout || from_.format != to_.format)
        return 0;
    const int channels = from_.channels();
    if (!NeedsResample()) {
        const auto bytes = size_t(frames_in) * channels * SampleFormatBytes(from_.format);
        out->insert(out->end(), src, src + bytes);
        return frames_in;
    }
    if (from_.format != SampleFormat::kF32) return 0;
    // Retain one sample for interpolation at block boundaries. Integer
    // phase avoids rounding drift and includes only samples actually emitted.
    const auto rate = std::int64_t(to_.sample_rate);
    const auto limit = (frames_in - 1) * rate;
    const auto count = phase_ > limit ? 0 : (limit - phase_) / from_.sample_rate + 1;
    if (count > INT_MAX) return 0;
    out->reserve(out->size() + size_t(count) * channels * sizeof(float));
    auto sample = [&](int frame, int channel) {
        if (frame < 0) return previous_[channel];
        float value;
        std::memcpy(&value, src + (size_t(frame)*channels+channel)*sizeof(float), sizeof(value));
        return value;
    };
    while (phase_ <= limit) {
        const int i = phase_ < 0 ? -1 : int(phase_ / rate);
        const float fraction = float(phase_ - i*rate) / float(rate);
        for (int c = 0; c < channels; ++c) {
            const float a = sample(i,c);
            const float value = fraction == 0 ? a : a + fraction*(sample(i+1,c)-a);
            const auto* p = reinterpret_cast<const std::uint8_t*>(&value);
            out->insert(out->end(), p, p + sizeof(float));
        }
        phase_ += from_.sample_rate;
    }
    previous_.resize(channels);
    for (int c = 0; c < channels; ++c) previous_[c] = sample(frames_in-1,c);
    phase_ -= frames_in * rate;
    return static_cast<int>(count);
}

}  // namespace XER::Media
