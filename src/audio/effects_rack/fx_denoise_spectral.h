#pragma once

#include <cstddef>
#include <string>
#include <memory>
#include <vector>

#include "audio/dsp_algorithms/dsp_stft_processor.h"

namespace XER::Audio::FX {

// Spectral noise reduction in the class of iZotope RX Voice De-noise /
// Waves NS1 / X-Noise: per-bin spectral subtraction over the STFT
// provided by the project DSP layer.
//
// The noise floor of each frequency bin is tracked adaptively with a
// fast-decay/slow-attack estimator (the minimum-statistics idea: noise
// is what persists when the signal is absent). Bins whose magnitude
// exceeds the floor by little get attenuated proportionally — the
// Wiener-ish gain of the classic Ephraim-Malah family — with a floor on
// the maximum attenuation so the result does not hollow out into
// musical noise.
//
// Optional explicit noise-profile learning: feed the processor a
// noise-only segment in LEARN mode and the bin floors lock onto the
// measured profile instead of adapting blindly.
class FxDenoiseSpectral {
public:
	FxDenoiseSpectral();
	~FxDenoiseSpectral();

	bool Initialize(float sample_rate, size_t fft_size = 1024, size_t hop_size = 256);

	void SetReductionDb(float db);       // how much noise to remove
	void SetFloorDb(float floor_db);     // max attenuation cap (negative)
	void SetLearnMode(bool learning);    // feed noise-only audio to profile
	void ClearNoiseProfile();
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	std::unique_ptr<DSP::STFTProcessor> stft_;
	std::vector<float> noise_floor_;     // per-bin magnitude floor
	std::vector<float> profile_;         // learned noise profile, if any
	std::vector<float> input_fifo_;
	std::vector<float> output_fifo_;
	bool learning_ = false;
	bool has_profile_ = false;
	size_t frames_processed_ = 0;

	float sample_rate_ = 48000.0f;
	float reduction_db_ = 12.0f;
	float floor_db_ = -30.0f;
	float mix_ = 1.0f;
};

}  // namespace XER::Audio::FX
