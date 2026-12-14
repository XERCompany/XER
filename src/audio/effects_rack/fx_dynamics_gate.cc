#include "fx_dynamics_gate.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float LinearToDb(float linear) {
	return 20.0f * std::log10(std::max(linear, 1e-9f));
}
}

DynamicsGate::DynamicsGate()
	: threshold_db_(-50.0f),
	  hold_samples_(256),
	  hold_counter_(0),
	  gate_open_(false),
	  gate_gain_(0.0f) {
	perf_counter_.Enable();
}

DynamicsGate::~DynamicsGate() = default;

void DynamicsGate::SetThresholdDb(float threshold_db) {
	threshold_db_ = threshold_db;
}

void DynamicsGate::SetHoldSamples(size_t hold_samples) {
	hold_samples_ = std::max<size_t>(1, hold_samples);
}

void DynamicsGate::SetSampleRate(float sample_rate) {
	if (sample_rate > 1000.0f) sample_rate_ = sample_rate;
}
void DynamicsGate::SetRangeDb(float range_db) {
	range_db_ = std::clamp(range_db, -80.0f, 0.0f);
}
void DynamicsGate::SetHysteresisDb(float hysteresis_db) {
	hysteresis_db_ = std::clamp(hysteresis_db, 0.0f, 12.0f);
}

bool DynamicsGate::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}

	perf_counter_.StartCounter("fx_gate");
	// Smoothed gate gain at the ACTUAL sample rate: fast ~3 ms close,
	// ~60 ms reopen — no clicks.
	const float close_coeff = 1.0f - std::exp(-1.0f / (0.003f * sample_rate_));
	const float open_coeff = 1.0f - std::exp(-1.0f / (0.060f * sample_rate_));
	// Envelope follower: 5ms attack / 50ms release. The detector must
	// not follow the instantaneous waveform — a low frequency tone
	// crosses any threshold twice per cycle and per-sample detection
	// chops every period.
	const float env_atk = 1.0f - std::exp(-1.0f / (0.005f * sample_rate_));
	const float env_rel = 1.0f - std::exp(-1.0f / (0.050f * sample_rate_));
	// Range floor: the closed gain in linear units.
	const float floor_gain = std::pow(10.0f, range_db_ / 20.0f);
	const float close_threshold = threshold_db_ - hysteresis_db_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float in = input[i];
		const float mag = std::abs(in);
		env_ += (mag - env_) * (mag > env_ ? env_atk : env_rel);
		const float level_db = LinearToDb(env_);

		// Hysteresis: opening threshold is higher than the closing one.
		// Without it a source hovering at the threshold chatters the
		// gate open/closed at the envelope rate.
		if (!gate_open_ && level_db >= threshold_db_) {
			gate_open_ = true;
			hold_counter_ = hold_samples_;
		} else if (gate_open_) {
			if (level_db >= close_threshold) {
				hold_counter_ = hold_samples_;
			} else if (hold_counter_ > 0) {
				--hold_counter_;
			} else {
				gate_open_ = false;
			}
		}

		const float target = gate_open_ ? 1.0f : floor_gain;
		const float coeff = target > gate_gain_ ? open_coeff : close_coeff;
		gate_gain_ += (target - gate_gain_) * coeff;
		output[i] = in * gate_gain_;
	}
	perf_counter_.StopCounter("fx_gate");
	return true;
}

std::string DynamicsGate::GetReport() const {
	return "Gate: th=" + std::to_string(threshold_db_) +
		", hold=" + std::to_string(hold_samples_) +
		", open=" + std::to_string(gate_open_ ? 1 : 0);
}

}  // namespace XER::Audio::FX
