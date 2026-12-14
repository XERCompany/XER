#include "fx_exciter_harmonic.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

FxExciterHarmonic::FxExciterHarmonic() = default;
FxExciterHarmonic::~FxExciterHarmonic() = default;

bool FxExciterHarmonic::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	UpdateFilter();
	return true;
}

void FxExciterHarmonic::SetHighpassHz(float hz) {
	hp_hz_ = std::clamp(hz, 500.0f, sample_rate_ * 0.45f);
	UpdateFilter();
}

void FxExciterHarmonic::SetDrive(float drive) {
	drive_ = std::clamp(drive, 1.0f, 10.0f);
}

void FxExciterHarmonic::SetHarmonicsBlend(float even_amount) {
	even_blend_ = std::clamp(even_amount, 0.0f, 1.0f);
}

void FxExciterHarmonic::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

void FxExciterHarmonic::UpdateFilter() {
	highpass_.Configure(DSP::BiquadType::HighPass, sample_rate_, hp_hz_, 0.7071f);
}

bool FxExciterHarmonic::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];

		const float hp = highpass_.ProcessSample(sample);

		// Odd harmonics come from symmetric clipping (tanh). Even
		// harmonics need asymmetry — half-wave-ish rectification folded
		// into the blend. The exciter classics mix both families because
		// even harmonics sound warm while odd ones sound bright/edgy.
		const float driven = hp * drive_;
		const float odd = std::tanh(driven);
		float even = driven + std::abs(driven);  // half-rectified shape
		even = std::tanh(even * 0.5f);
		const float shaped = odd * (1.0f - even_blend_) + even * even_blend_;

		// Blend only the *generated* content (shaped minus original band)
		// back in — the dry band stays unaltered, so the effect adds
		// harmonics instead of re-EQing what was already there.
		const float generated = shaped - std::tanh(hp * 1.0f);
		output[i] = sample + generated * mix_ * 0.5f;
	}
	return true;
}

void FxExciterHarmonic::Reset() {
	highpass_.Reset();
}

std::string FxExciterHarmonic::GetReport() const {
	return "Exciter: hp=" + std::to_string(hp_hz_) + "Hz drive=" +
		std::to_string(drive_) + " even=" + std::to_string(even_blend_);
}

}  // namespace XER::Audio::FX
