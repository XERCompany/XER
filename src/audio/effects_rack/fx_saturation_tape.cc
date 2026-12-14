#include "fx_saturation_tape.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxSaturationTape::FxSaturationTape() = default;
FxSaturationTape::~FxSaturationTape() = default;

bool FxSaturationTape::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	// Memory time constant ~ the magnetization relaxation of tape:
	// sub-millisecond, so it eats only the sharpest transients.
	const float tau_ms = 0.35f;
	memory_coeff_ = std::exp(-1.0f / (tau_ms * 0.001f * sample_rate_));
	oversampler_ready_ = oversampler_.Initialize(4, sample_rate);
	return true;
}

void FxSaturationTape::SetDrive(float drive) {
	drive_ = std::clamp(drive, 1.0f, 20.0f);
}

void FxSaturationTape::SetAsymmetry(float asymmetry) {
	asymmetry_ = std::clamp(asymmetry, -1.0f, 1.0f);
}

void FxSaturationTape::SetHysteresis(float amount) {
	hysteresis_ = std::clamp(amount, 0.0f, 1.0f);
}

void FxSaturationTape::SetLaw(ShaperLaw law) {
	law_ = law;
}

void FxSaturationTape::SetOutputGainDb(float gain_db) {
	output_gain_ = std::pow(10.0f, gain_db / 20.0f);
}

void FxSaturationTape::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

float FxSaturationTape::Shape(float x) const {
	switch (law_) {
	case ShaperLaw::HARD:
		// Cubic soft-clip: exact linear behavior under 1/3, flat beyond 1.
		if (x > 1.0f) return 2.0f / 3.0f;
		if (x < -1.0f) return -2.0f / 3.0f;
		return x - x * x * x / 3.0f;
	case ShaperLaw::WARM:
		// arctan: gentler onset than tanh, prominent even harmonics once
		// asymmetrically biased. Normalized to unit small-signal gain.
		return std::atan(x) * (2.0f / 3.14159265358979f) * 2.0f;
	case ShaperLaw::SOFT:
	default:
		return std::tanh(x);
	}
}

bool FxSaturationTape::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float dry = 1.0f - mix_;
	// The entire nonlinear chain (hysteresis memory + bias + shaper)
	// runs inside the oversampler when available — tape saturation is
	// exactly the heavy-harmonic case that aliases at base rate.
	// The memory coefficient is rescaled for the oversampled rate:
	// coeff_os = coeff^(1/factor) keeps the same time constant.
	const float drive = drive_;
	const float hyst = hysteresis_;
	const float bias = asymmetry_ * 0.3f;
	const float inv_drive = 1.0f / drive_;
	const bool os = oversampler_ready_;
	const float mem_coeff_os = os
		? std::pow(memory_coeff_, 1.0f / 4.0f)
		: memory_coeff_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];
		auto stage = [&](float in) {
			float driven = in * drive;
			memory_state_ = mem_coeff_os * memory_state_ +
				(1.0f - mem_coeff_os) * driven;
			driven = driven * (1.0f - hyst) + memory_state_ * hyst;
			// Asymmetric bias before shaping, subtracted back out so
			// silence stays silent; what remains is the even-harmonic
			// residue. Normalized to unity small-signal gain.
			return (Shape(driven + bias) - Shape(bias)) * inv_drive;
		};

		const float shaped = os
			? oversampler_.Process(sample, stage)
			: stage(sample);
		output[i] = sample * dry + shaped * mix_ * output_gain_;
	}
	return true;
}

void FxSaturationTape::Reset() {
	memory_state_ = 0.0f;
	oversampler_.Reset();
}

std::string FxSaturationTape::GetReport() const {
	const char* law = law_ == ShaperLaw::SOFT ? "soft" : law_ == ShaperLaw::HARD ? "hard" : "warm";
	return std::string("TapeSaturation: law=") + law +
		" drive=" + std::to_string(drive_) +
		" asym=" + std::to_string(asymmetry_) +
		" hyst=" + std::to_string(hysteresis_);
}

}  // namespace XER::Audio::FX
