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
	oversampler_ready_ = oversampler_.Initialize(4, sample_rate);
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
	const bool os = oversampler_ready_;
	const float drive = drive_;
	const float blend = even_blend_;
	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];

		// The highpass is linear — it stays at base rate. Only the
		// harmonic generation is nonlinear, and it is the worst-case
		// aliaser in the rack: it *creates* even/odd harmonics of an
		// already-high band, which at base rate mostly land above
		// Nyquist and fold back inharmonically. Runs at 4x.
		const float hp = highpass_.ProcessSample(sample);
		auto generate = [&](float v) {
			const float driven = v * drive;
			const float odd = std::tanh(driven);
			float even = driven + std::abs(driven);  // half-rectified
			even = std::tanh(even * 0.5f);
			const float shaped = odd * (1.0f - blend) + even * blend;
			// Only the *generated* content (minus the unity-drive pass)
			// blends back — the dry band stays unaltered.
			return shaped - std::tanh(v * 1.0f);
		};
		const float generated = os
			? oversampler_.Process(hp, generate)
			: generate(hp);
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
