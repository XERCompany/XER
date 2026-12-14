#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <memory>

namespace XER::Audio::Core {

enum class AudioBitDepth {
    BITS_8,
    BITS_16,
    BITS_24,
    BITS_32,
    FLOAT_32,
    FLOAT_64
};

// Bit-reduction without dither quantizes the signal coherently — the
// error is correlated with the input and audible as distortion, not
// noise. TPDF (triangular probability density, peak amplitude 1 LSB at
// the target depth) decorrelates the error per the standard references
// (Lipshitz/Vanderkooy; Prism Sound and Audio Precision application
// notes) and is the correct default for any reduction to integer PCM.
enum class DitherMode {
    NONE,
    TPDF,
    // TPDF plus first-order error-feedback noise shaping: the
    // quantization error of each sample is fed forward into the next
    // sample of the SAME channel before quantization, which high-pass
    // shapes the noise floor toward Nyquist where hearing is least
    // sensitive (the classic Lipshitz first-order shaper). This is the
    // mastering-grade mode for final bit reduction; the ~4-5 dB noise
    // power increase at Nyquist is more than paid back by the 10+ dB
    // reduction in the 2-6 kHz sensitivity region.
    SHAPED_TPDF
};

class AudioBitDepthConverter {
public:
    AudioBitDepthConverter();
    ~AudioBitDepthConverter();

    // Conversion
    bool ConvertBuffer(
        const void* input_buffer,
        AudioBitDepth input_depth,
        void* output_buffer,
        AudioBitDepth output_depth,
        size_t sample_count
    );

    // Batch conversion
    bool ConvertMultiChannel(
        const std::vector<const void*>& input_buffers,
        AudioBitDepth input_depth,
        std::vector<void*>& output_buffers,
        AudioBitDepth output_depth,
        size_t sample_count,
        int channel_count
    );

    // Utilities
    static size_t GetBytesPerSample(AudioBitDepth depth);
    static bool IsFloatingPoint(AudioBitDepth depth);
    static bool IsSupported(AudioBitDepth depth);

    // Normalization
    bool NormalizeSamples(float* samples, size_t count, float gain = 1.0f);
    bool DenormalizeSamples(const float* samples, void* output, AudioBitDepth depth, size_t count);

    // Dither control — applies to reductions into integer PCM
    // (float->16/8, 16->8). TPDF is the default; pass NONE when the
    // signal is already dithered or for bit-exact diagnostic transfers.
    void SetDitherMode(DitherMode mode) { dither_mode_ = mode; }
    DitherMode GetDitherMode() const { return dither_mode_; }

    // Channel count of interleaved material for noise-shaped feedback.
    // Error feedback MUST NOT cross channels — the shaper state keeps
    // one residual per channel and strides through interleaved blocks,
    // so multichannel streams shape correctly instead of coupling.
    // 1 (mono/non-interleaved) is the default and the right answer for
    // the deinterleaved multi-channel API paths.
    void SetChannelStride(int channels) {
        channel_stride_ = channels < 1 ? 1 : (channels > 16 ? 16 : channels);
        for (int c = 0; c < 16; ++c) shape_error_[c] = 0.0f;
    }

private:
    std::vector<uint8_t> temp_buffer_;
    DitherMode dither_mode_ = DitherMode::TPDF;
    uint32_t rng_state_ = 0x9E3779B9u;
    int channel_stride_ = 1;
    float shape_error_[16] = {};

    // xorshift32 — cheap, deterministic enough for dither, no <random>
    // allocation or locking. Dither noise must be white and independent
    // of the signal, both of which this satisfies.
    uint32_t NextRandom();
    // Triangular PDF in [-1, +1) LSB — sum of two independent uniforms.
    float NextTPDF();

    bool Convert8To16(const uint8_t* in, int16_t* out, size_t count);
    bool Convert16To8(const int16_t* in, uint8_t* out, size_t count);
    bool Convert8ToFloat(const uint8_t* in, float* out, size_t count);
    bool Convert16ToFloat(const int16_t* in, float* out, size_t count);
    bool Convert32ToFloat(const int32_t* in, float* out, size_t count);
    bool ConvertDoubleToFloat(const double* in, float* out, size_t count);
    bool ConvertFloatTo16(const float* in, int16_t* out, size_t count);
};

}  // namespace XER::Audio::Core
