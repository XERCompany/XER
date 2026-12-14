#include "fx_dynamics_expander.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float DbToLinear(float db_value) {
	return std::pow(10.0f, db_value / 20.0f);
}

float LinearToDb(float linear) {
	return 20.0f * std::log10(std::max(linear, 1e-9f));
}
}

DynamicsExpander::DynamicsExpander()
	: mutex_("dynamics_expander"),
	  threshold_db_(-40.0f),
	  ratio_(2.0f),
	  range_db_(18.0f) {}

DynamicsExpander::~DynamicsExpander() = default;

void DynamicsExpander::SetThresholdDb(float threshold_db) {
	threshold_db_ = threshold_db;
}

void DynamicsExpander::SetRatio(float ratio) {
	ratio_ = std::max(1.0f, ratio);
}

void DynamicsExpander::SetRangeDb(float range_db) {
	range_db_ = std::max(0.0f, range_db);
}

bool DynamicsExpander::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}

	// Envelope follower for detection — per-sample instantaneous level
	// would modulate the gain inside every cycle of a low frequency,
	// which is audible as severe distortion, not expansion.
	const float env_atk = 1.0f - std::exp(-1.0f / (0.005f * 48000.0f));
	const float env_rel = 1.0f - std::exp(-1.0f / (0.080f * 48000.0f));
	// Gain smoothing: expansion opens fast (~10ms) and closes slowly
	// (~150ms) — the slow close keeps the noise floor fade inaudible,
	// the fast open passes transients unattenuated.
	const float gain_up = 1.0f - std::exp(-1.0f / (0.010f * 48000.0f));
	const float gain_down = 1.0f - std::exp(-1.0f / (0.150f * 48000.0f));

	for (size_t i = 0; i < frame_count; ++i) {
		const float in = input[i];
		const float mag = std::abs(in);
		env_ += (mag - env_) * (mag > env_ ? env_atk : env_rel);
		const float level_db = LinearToDb(env_);

		float target_db = 0.0f;
		if (level_db < threshold_db_) {
			const float below = threshold_db_ - level_db;
			target_db = -std::min(range_db_, below * (ratio_ - 1.0f));
		}

		// Smooth the gain in the log domain — gain changes are then
		// constant-rate in dB, which is what the ear expects of a
		// level-dependent gain element.
		const float coeff = target_db < gain_db_ ? gain_down : gain_up;
		gain_db_ += (target_db - gain_db_) * coeff;
		if (std::fabs(target_db - gain_db_) < 0.01f) gain_db_ = target_db;
		output[i] = in * DbToLinear(gain_db_);
	}
	return true;
}

std::string DynamicsExpander::GetReport() const {
	return "Expander: th=" + std::to_string(threshold_db_) +
		", ratio=" + std::to_string(ratio_) +
		", range=" + std::to_string(range_db_);
}

}  // namespace XER::Audio::FX
