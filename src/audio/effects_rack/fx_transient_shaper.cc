#include "fx_transient_shaper.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {

float DbToLin(float db) {
	return std::pow(10.0f, db / 20.0f);
}

}  // namespace

FxTransientShaper::FxTransientShaper() = default;
FxTransientShaper::~FxTransientShaper() = default;

bool FxTransientShaper::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	return true;
}

void FxTransientShaper::SetAttackGainDb(float gain_db) {
	attack_gain_db_ = std::clamp(gain_db, -24.0f, 24.0f);
}

void FxTransientShaper::SetSustainGainDb(float gain_db) {
	sustain_gain_db_ = std::clamp(gain_db, -24.0f, 24.0f);
}

void FxTransientShaper::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxTransientShaper::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}

	// Two followers: fast (~2 ms) catches the transient edge, slow
	// (~50 ms) holds the body reference. Their ratio is the transient
	// detector — the standard Transient-Designer topology.
	const float fast_coeff = std::exp(-1.0f / (0.002f * sample_rate_));
	const float slow_coeff = std::exp(-1.0f / (0.050f * sample_rate_));
	// Gain changes are smoothed over ~5 ms to avoid zipper noise.
	const float smooth_coeff = std::exp(-1.0f / (0.005f * sample_rate_));

	const float attack_lin = DbToLin(attack_gain_db_);
	const float sustain_lin = DbToLin(sustain_gain_db_);
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float abs_sample = std::abs(input[i]);
		envelope_fast_ = std::max(abs_sample, envelope_fast_ * fast_coeff);
		envelope_slow_ = std::max(abs_sample, envelope_slow_ * slow_coeff);

		// Rising edge: fast envelope runs ahead of the slow one.
		const bool attacking = envelope_fast_ > envelope_slow_ * 1.05f;
		const float target = attacking ? attack_lin : sustain_lin;

		gain_smooth_ = smooth_coeff * gain_smooth_ + (1.0f - smooth_coeff) * target;
		output[i] = input[i] * (dry + mix_ * gain_smooth_);
	}
	return true;
}

void FxTransientShaper::Reset() {
	envelope_fast_ = 0.0f;
	envelope_slow_ = 0.0f;
	gain_smooth_ = 1.0f;
}

std::string FxTransientShaper::GetReport() const {
	return "TransientShaper: attack=" + std::to_string(attack_gain_db_) +
		"dB sustain=" + std::to_string(sustain_gain_db_) + "dB";
}

}  // namespace XER::Audio::FX
