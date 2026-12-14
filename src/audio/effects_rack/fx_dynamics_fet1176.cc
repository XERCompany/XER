#include "fx_dynamics_fet1176.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float DbToLin(float db) {
	return std::pow(10.0f, db / 20.0f);
}
float CoeffForMs(float ms, float sample_rate) {
	return std::exp(-1.0f / (ms * 0.001f * sample_rate));
}
}

FxDynamicsFet1176::FxDynamicsFet1176() = default;
FxDynamicsFet1176::~FxDynamicsFet1176() = default;

bool FxDynamicsFet1176::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	return true;
}

void FxDynamicsFet1176::SetInputDrive(float drive) {
	input_drive_ = std::clamp(drive, 0.0f, 1.0f);
}
void FxDynamicsFet1176::SetRatio(Ratio ratio) {
	ratio_ = ratio;
}
void FxDynamicsFet1176::SetAttackMs(float ms) {
	attack_ms_ = std::clamp(ms, 0.02f, 0.8f);
}
void FxDynamicsFet1176::SetReleaseMs(float ms) {
	release_ms_ = std::clamp(ms, 20.0f, 1000.0f);
}
void FxDynamicsFet1176::SetOutputDb(float db) {
	output_db_ = std::clamp(db, -20.0f, 20.0f);
}
void FxDynamicsFet1176::SetColor(float amount) {
	color_ = std::clamp(amount, 0.0f, 1.0f);
}

float FxDynamicsFet1176::RatioValue() const {
	switch (ratio_) {
		case Ratio::R8: return 8.0f;
		case Ratio::R12: return 12.0f;
		case Ratio::R20: return 20.0f;
		case Ratio::ALL_IN: return 32.0f;
		case Ratio::R4:
		default: return 4.0f;
	}
}

bool FxDynamicsFet1176::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float atk = CoeffForMs(attack_ms_, sample_rate_);
	const float rel = CoeffForMs(release_ms_, sample_rate_);
	const float ratio = RatioValue();
	// Implicit fixed threshold; input drive pushes the program over it.
	const float threshold = 0.2f;
	const float drive_lin = 1.0f + input_drive_ * 4.0f;
	const float out_gain = DbToLin(output_db_);
	// Color drive of the output stage.
	const float stage_drive = 1.0f + color_ * 3.0f;

	for (size_t i = 0; i < frame_count; ++i) {
		float x = input[i] * drive_lin;
		const float mag = std::fabs(x);
		// Peak-style instantaneous detection — FET cells tracked the
		// waveform, not a smoothed energy curve.
		env_ = std::max(mag, env_ * rel);

		float over = (env_ / threshold) - 1.0f;
		over = std::max(over, 0.0f);
		// Hard knee compression: the unit's aggression comes partly from
		// there being no knee at all in the lower ratios. ALL_IN adds a
		// progressive knee bend — the buttons interact in the analog
		// cell and the effective curve distorts upward with drive.
		float slope = (1.0f - 1.0f / ratio);
		if (ratio_ == Ratio::ALL_IN) {
			slope *= 1.0f + over * 0.35f;
		}
		const float gr_lin = (over > 0.0f)
			? 1.0f / (1.0f + over * slope * 3.0f)
			: 1.0f;

		// Gain cell: microsecond-fast attack when reduction deepens.
		const float coeff = (gr_lin < gain_lin_) ? atk : rel;
		gain_lin_ = gr_lin + (gain_lin_ - gr_lin) * coeff;

		x = x * gain_lin_;

		// Output stage: soft asymmetric saturation with a memory of the
		// previous excursion — the class-A stage colors hardest exactly
		// where gain reduction is deepest, which is why heavy reduction
		// on this unit reads as thickness rather than squashed dynamics.
		if (color_ > 0.0f) {
			const float biased = x * stage_drive + stage_mem_ * 0.15f;
			float shaped = std::tanh(biased);
			shaped = shaped / std::tanh(stage_drive);
			stage_mem_ = x;
			x = x * (1.0f - color_ * 0.5f) + shaped * (color_ * 0.5f + 0.5f - 0.5f);
		}

		output[i] = x * out_gain;
	}
	return true;
}

void FxDynamicsFet1176::Reset() {
	env_ = 0.0f;
	gain_lin_ = 1.0f;
	stage_mem_ = 0.0f;
}

std::string FxDynamicsFet1176::GetReport() const {
	return "FET1176: ratio=" + std::to_string(RatioValue()) +
	       (ratio_ == Ratio::ALL_IN ? " (all-in)" : "");
}

}  // namespace XER::Audio::FX
