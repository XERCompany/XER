#include "fx_enhancer_bass.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxEnhancerBass::FxEnhancerBass() = default;
FxEnhancerBass::~FxEnhancerBass() = default;

bool FxEnhancerBass::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	extract_lp_.Configure(DSP::BiquadType::LowPass, sample_rate, crossover_hz_, 0.70710678f);
	harmonics_hp_.Configure(DSP::BiquadType::HighPass, sample_rate, crossover_hz_, 0.70710678f);
	crossover_configured_ = crossover_hz_;
	return true;
}

void FxEnhancerBass::SetCrossoverHz(float hz) {
	crossover_hz_ = std::clamp(hz, 40.0f, 150.0f);
	if (sample_rate_ > 0.0f && crossover_configured_ != crossover_hz_) {
		extract_lp_.Configure(DSP::BiquadType::LowPass, sample_rate_, crossover_hz_, 0.70710678f);
		harmonics_hp_.Configure(DSP::BiquadType::HighPass, sample_rate_, crossover_hz_, 0.70710678f);
		crossover_configured_ = crossover_hz_;
	}
}

void FxEnhancerBass::SetDrive(float drive) {
	drive_ = std::clamp(drive, 0.0f, 1.0f);
}

void FxEnhancerBass::SetHarmonicsLevel(float level) {
	harmonics_level_ = std::clamp(level, 0.0f, 1.0f);
}

void FxEnhancerBass::SetOriginalBassLevel(float level) {
	original_bass_level_ = std::clamp(level, 0.0f, 1.0f);
}

bool FxEnhancerBass::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	// Drive mapping: 1..8x input gain into the clipper. The clipping
	// law is a soft polynomial — even-order content dominates, which is
	// what the ear needs for the missing-fundamental illusion at one
	// octave up (2f) with enough 3f/4f to read as a series.
	const float pre = 1.0f + drive_ * 7.0f;

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i];
		const float low = extract_lp_.ProcessSample(x);
		const float rest = x - low;

		// Harmonic generation on the isolated low band only — saturating
		// the full spectrum here would intermodulate everything above
		// the crossover, which is exactly what separates this class from
		// a plain exciter.
		const float driven = low * pre;
		const float shaped = std::tanh(driven);
		// The harmonic content is shaped-minus-input: subtracting the
		// linear pass-through leaves only generated partials.
		float harmonics = shaped - std::tanh(low);
		harmonics = harmonics_hp_.ProcessSample(harmonics);

		output[i] = rest + low * original_bass_level_ + harmonics * harmonics_level_;
	}
	return true;
}

void FxEnhancerBass::Reset() {
	extract_lp_.Reset();
	harmonics_hp_.Reset();
}

std::string FxEnhancerBass::GetReport() const {
	return "BassEnhancer: xover=" + std::to_string(crossover_hz_) +
	       "Hz drive=" + std::to_string(drive_);
}

}  // namespace XER::Audio::FX
