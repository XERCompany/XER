#include "audio_bit_depth_converter.h"

#include <cstring>
#include <algorithm>
#include <cmath>

namespace XER::Audio::Core {

AudioBitDepthConverter::AudioBitDepthConverter() {}

AudioBitDepthConverter::~AudioBitDepthConverter() {}

bool AudioBitDepthConverter::ConvertBuffer(
    const void* input_buffer,
    AudioBitDepth input_depth,
    void* output_buffer,
    AudioBitDepth output_depth,
    size_t sample_count) {
    
    if (!input_buffer || !output_buffer || sample_count == 0) {
        return false;
    }

    if (input_depth == output_depth) {
        size_t byte_size = sample_count * GetBytesPerSample(input_depth);
        std::memcpy(output_buffer, input_buffer, byte_size);
        return true;
    }

    // Handle common conversions
    if (input_depth == AudioBitDepth::BITS_8 && output_depth == AudioBitDepth::BITS_16) {
        return Convert8To16(static_cast<const uint8_t*>(input_buffer),
                           static_cast<int16_t*>(output_buffer), sample_count);
    }
    
    if (input_depth == AudioBitDepth::BITS_16 && output_depth == AudioBitDepth::BITS_8) {
        return Convert16To8(static_cast<const int16_t*>(input_buffer),
                           static_cast<uint8_t*>(output_buffer), sample_count);
    }

    if (input_depth == AudioBitDepth::BITS_8 && output_depth == AudioBitDepth::FLOAT_32) {
        return Convert8ToFloat(static_cast<const uint8_t*>(input_buffer),
                               static_cast<float*>(output_buffer), sample_count);
    }

    if (input_depth == AudioBitDepth::BITS_32 && output_depth == AudioBitDepth::FLOAT_32) {
        return Convert32ToFloat(static_cast<const int32_t*>(input_buffer),
                                static_cast<float*>(output_buffer), sample_count);
    }

    if (input_depth == AudioBitDepth::FLOAT_64 && output_depth == AudioBitDepth::FLOAT_32) {
        return ConvertDoubleToFloat(static_cast<const double*>(input_buffer),
                                    static_cast<float*>(output_buffer), sample_count);
    }

    if (input_depth == AudioBitDepth::BITS_16 && output_depth == AudioBitDepth::FLOAT_32) {
        return Convert16ToFloat(static_cast<const int16_t*>(input_buffer),
                               static_cast<float*>(output_buffer), sample_count);
    }

    if (input_depth == AudioBitDepth::FLOAT_32 && output_depth == AudioBitDepth::BITS_16) {
        return ConvertFloatTo16(static_cast<const float*>(input_buffer),
                               static_cast<int16_t*>(output_buffer), sample_count);
    }

    return false;
}

bool AudioBitDepthConverter::ConvertMultiChannel(
    const std::vector<const void*>& input_buffers,
    AudioBitDepth input_depth,
    std::vector<void*>& output_buffers,
    AudioBitDepth output_depth,
    size_t sample_count,
    int channel_count) {
    
    if (input_buffers.size() != output_buffers.size() || 
        static_cast<int>(input_buffers.size()) != channel_count) {
        return false;
    }

    for (int ch = 0; ch < channel_count; ++ch) {
        if (!ConvertBuffer(input_buffers[ch], input_depth, output_buffers[ch], output_depth, sample_count)) {
            return false;
        }
    }

    return true;
}

size_t AudioBitDepthConverter::GetBytesPerSample(AudioBitDepth depth) {
    switch (depth) {
        case AudioBitDepth::BITS_8: return 1;
        case AudioBitDepth::BITS_16: return 2;
        case AudioBitDepth::BITS_24: return 3;
        case AudioBitDepth::BITS_32: return 4;
        case AudioBitDepth::FLOAT_32: return 4;
        case AudioBitDepth::FLOAT_64: return 8;
        default: return 0;
    }
}

bool AudioBitDepthConverter::IsFloatingPoint(AudioBitDepth depth) {
    return depth == AudioBitDepth::FLOAT_32 ||
           depth == AudioBitDepth::FLOAT_64;
}

bool AudioBitDepthConverter::IsSupported(AudioBitDepth depth) {
    return depth == AudioBitDepth::BITS_8 ||
           depth == AudioBitDepth::BITS_16 ||
           depth == AudioBitDepth::BITS_24 ||
           depth == AudioBitDepth::BITS_32 ||
           depth == AudioBitDepth::FLOAT_32 ||
           depth == AudioBitDepth::FLOAT_64;
}

bool AudioBitDepthConverter::NormalizeSamples(float* samples, size_t count, float gain) {
    if (!samples || count == 0) return false;
    
    for (size_t i = 0; i < count; ++i) {
        samples[i] = std::clamp(samples[i] * gain, -1.0f, 1.0f);
    }
    
    return true;
}

bool AudioBitDepthConverter::DenormalizeSamples(const float* samples, void* output, AudioBitDepth depth, size_t count) {
    if (!samples || !output || count == 0) return false;
    
    return ConvertBuffer(samples, AudioBitDepth::FLOAT_32, output, depth, count);
}

bool AudioBitDepthConverter::Convert8To16(const uint8_t* in, int16_t* out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        // Convert unsigned 8-bit to signed 16-bit
        out[i] = static_cast<int16_t>((in[i] - 128) << 8);
    }
    return true;
}

bool AudioBitDepthConverter::Convert16To8(const int16_t* in, uint8_t* out, size_t count) {
    const bool dither = (dither_mode_ == DitherMode::TPDF);
    for (size_t i = 0; i < count; ++i) {
        // Signed 16-bit to unsigned 8-bit. Arithmetic shift truncates
        // negative halves incoherently — scale in float, round to
        // nearest, and apply TPDF dither at the 8-bit LSB (256 steps of
        // the 16-bit input) so the quantization error stays white.
        float scaled = static_cast<float>(in[i]) * (128.0f / 32768.0f);
        if (dither) {
            scaled += NextTPDF() * 0.5f * (128.0f / 32768.0f) * 2.0f;
        }
        int32_t q = static_cast<int32_t>(std::lrintf(scaled)) + 128;
        q = std::clamp(q, 0, 255);
        out[i] = static_cast<uint8_t>(q);
    }
    return true;
}

bool AudioBitDepthConverter::Convert8ToFloat(const uint8_t* in, float* out, size_t count) {
    const float scale = 1.0f / 128.0f;
    for (size_t i = 0; i < count; ++i) {
        // u8 PCM is unsigned-biased around 128.
        out[i] = (static_cast<float>(in[i]) - 128.0f) * scale;
    }
    return true;
}

bool AudioBitDepthConverter::Convert16ToFloat(const int16_t* in, float* out, size_t count) {
    const float scale = 1.0f / 32768.0f;
    for (size_t i = 0; i < count; ++i) {
        out[i] = in[i] * scale;
    }
    return true;
}

bool AudioBitDepthConverter::Convert32ToFloat(const int32_t* in, float* out, size_t count) {
    const float scale = 1.0f / 2147483648.0f;   // 2^-31
    for (size_t i = 0; i < count; ++i) {
        out[i] = static_cast<float>(in[i]) * scale;
    }
    return true;
}

bool AudioBitDepthConverter::ConvertDoubleToFloat(const double* in, float* out, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        out[i] = static_cast<float>(in[i]);
    }
    return true;
}

bool AudioBitDepthConverter::ConvertFloatTo16(const float* in, int16_t* out, size_t count) {
    const bool dither = (dither_mode_ == DitherMode::TPDF || dither_mode_ == DitherMode::SHAPED_TPDF);
    const bool shaped = (dither_mode_ == DitherMode::SHAPED_TPDF);
    const int stride = channel_stride_ < 1 ? 1 : channel_stride_;
    for (size_t i = 0; i < count; ++i) {
        const int ch = static_cast<int>(i % static_cast<size_t>(stride));
        float clamped = std::clamp(in[i], -1.0f, 1.0f);
        float scaled = clamped * 32767.0f;
        if (shaped) {
            // Error feedback: the previous residual of THIS channel is
            // added before quantization — first-order high-pass shaping
            // of the noise floor (see the enum documentation).
            scaled += shape_error_[ch];
        }
        if (dither) {
            // 1 LSB peak-to-peak triangular dither before rounding.
            scaled += NextTPDF() * 1.0f;
        }
        // Round-to-nearest (the plain cast truncates toward zero, which
        // both distorts and biases the noise floor).
        int32_t q = static_cast<int32_t>(std::lrintf(scaled));
        q = std::clamp(q, -32768, 32767);
        if (shaped) {
            // Residual of the pre-quantized (unclamped) value; clamping
            // prevents runaway on overload transients.
            shape_error_[ch] = std::clamp(scaled - static_cast<float>(q), -2.0f, 2.0f);
        }
        out[i] = static_cast<int16_t>(q);
    }
    return true;
}

uint32_t AudioBitDepthConverter::NextRandom() {
    rng_state_ ^= rng_state_ << 13;
    rng_state_ ^= rng_state_ >> 17;
    rng_state_ ^= rng_state_ << 5;
    return rng_state_;
}

float AudioBitDepthConverter::NextTPDF() {
    const float scale = 1.0f / 4294967296.0f;  // 2^-32, uniform [0,1)
    const float u1 = static_cast<float>(NextRandom()) * scale;
    const float u2 = static_cast<float>(NextRandom()) * scale;
    return (u1 - u2) * 2.0f;  // triangular over [-1, +1)
}

}  // namespace XER::Audio::Core
