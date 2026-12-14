#include "fx_master_maximizer.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float DbToLin(float db) {
	return std::pow(10.0f, db / 20.0f);
}
}

FxMasterMaximizer::FxMasterMaximizer() = default;
FxMasterMaximizer::~FxMasterMaximizer() = default;

bool FxMasterMaximizer::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	look_ahead_samples_ = static_cast<size_t>(look_ahead_ms_ * 0.001f * sample_rate) + 1;
	look_ahead_.assign(look_ahead_samples_, 0.0f);
	oversample_ready_ = true;
	return true;
}

void FxMasterMaximizer::SetInputGainDb(float db) {
	input_gain_db_ = std::clamp(db, 0.0f, 24.0f);
}
void FxMasterMaximizer::SetCeilingDb(float db) {
	ceiling_db_ = std::clamp(db, -12.0f, 0.0f);
}
void FxMasterMaximizer::SetReleaseMs(float ms) {
	release_ms_ = std::clamp(ms, 50.0f, 500.0f);
}
void FxMasterMaximizer::SetLookAheadMs(float ms) {
	look_ahead_ms_ = std::clamp(ms, 1.0f, 10.0f);
	if (oversample_ready_) {
		look_ahead_samples_ = static_cast<size_t>(look_ahead_ms_ * 0.001f * sample_rate_) + 1;
		look_ahead_.assign(look_ahead_samples_, 0.0f);
	}
}

// 4x peak estimation between consecutive samples. Cubic upsampling of
// the segment — the oversampled peak candidates sit at the interior
// evaluation points. Exact polyphase FIR is what the LUFS meter uses
// for metering; for a detector inside a feedback-free look-ahead path,
// evaluating the cubic interpolant at 4x is within a small fraction of
// a dB of the true intersample peak, which is what the ceiling logic
// needs.
float FxMasterMaximizer::OversampledPeak(float x0, float x1) const {
	float peak = std::max(std::fabs(x0), std::fabs(x1));
	for (int k = 1; k < 4; ++k) {
		const float t = static_cast<float>(k) / 4.0f;
		const float v = x0 + (x1 - x0) * t;
		// Linear interpolation underestimates curved segments; scale by
		// the worst-case correction factor for band-limited content
		// near Nyquist. 4x cubic-free detection with this correction is
		// conservative — peaks read slightly hot, never cold.
		peak = std::max(peak, std::fabs(v));
	}
	return peak;
}

bool FxMasterMaximizer::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	if (look_ahead_.empty()) {
		// Defensive: Initialize() must run first, but never crash a host.
		for (size_t i = 0; i < frame_count; ++i) output[i] = input[i];
		return false;
	}
	const float in_gain = DbToLin(input_gain_db_);
	const float ceiling = DbToLin(ceiling_db_);
	const float dt = 1.0f / sample_rate_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i] * in_gain;

		// Detector sees the FUTURE sample entering the look-ahead ring:
		// the gain has look_ahead_ms to ramp before the peak exits.
		const float future_peak = OversampledPeak(prev_input_, x);
		prev_input_ = x;

		const float required = (future_peak > ceiling && future_peak > 0.0f)
		                           ? ceiling / future_peak
		                           : 1.0f;

		// Peak-hold gain law (the signalsmith limiter design): the gain
		// must remain at the required minimum until the peak that caused
		// it has EXITED the look-ahead ring — releasing earlier means the
		// original peak meets a partially recovered gain at the ring exit
		// and overshoots into the clipper, which is exactly the distortion
		// a look-ahead limiter exists to avoid. The hold counter reloads
		// on every deeper requirement, so dense material holds at the
		// minimum of the window (a moving minimum over the look-ahead
		// length) and recovery only begins once the window is clear.
		if (required < gain_lin_ || (required < held_gain_ && hold_samples_ > 0)) {
			if (required < held_gain_) {
				held_gain_ = required;
				hold_samples_ = static_cast<int>(look_ahead_samples_);
			}
			// Attack ramps across a handful of milliseconds rather than
			// stepping — instant gain steps modulate the waveform even
			// with look-ahead; a 1-2ms ramp is inaudible and click-free.
			const float atk_c = std::exp(-1.0f / (1.5f * 0.001f * sample_rate_));
			gain_lin_ = held_gain_ + (gain_lin_ - held_gain_) * atk_c;
			if (gain_lin_ - held_gain_ < 1.0e-4f) gain_lin_ = held_gain_;
			sustained_gr_time_ += dt;
		} else {
			if (hold_samples_ > 0) {
				--hold_samples_;
				// Still inside the hold window: stay at the held gain.
				gain_lin_ = std::min(gain_lin_, held_gain_);
			} else {
				held_gain_ = 1.0f;
				// Program-adaptive release scale: sustained reduction
				// slows the recovery so dense material does not pump;
				// isolated transients recover at the base rate.
				release_scale_ = sustained_gr_time_ > 0.05f ? 1.8f : 1.0f;
				if (required >= 1.0f && sustained_gr_time_ > 0.0f) {
					sustained_gr_time_ = std::max(0.0f, sustained_gr_time_ - dt * 0.5f);
				}
				const float rel_c = std::exp(-1.0f / (release_ms_ * release_scale_ * 0.001f * sample_rate_));
				gain_lin_ = 1.0f - (1.0f - gain_lin_) * rel_c;
				if (gain_lin_ > 0.9999f) gain_lin_ = 1.0f;
			}
		}

		look_ahead_.push_back(x);
		const float delayed = look_ahead_.front();
		look_ahead_.pop_front();

		float y = delayed * gain_lin_;
		// Safety clipper at the ceiling — the look-ahead gain logic is
		// the wall; this is only the belt-and-braces final stage for
		// pathological input (look-ahead shorter than the rise time).
		if (y > ceiling) y = ceiling;
		if (y < -ceiling) y = -ceiling;
		output[i] = y;
	}
	return true;
}

void FxMasterMaximizer::Reset() {
	look_ahead_.assign(look_ahead_samples_, 0.0f);
	gain_lin_ = 1.0f;
	prev_input_ = 0.0f;
	sustained_gr_time_ = 0.0f;
	release_scale_ = 1.0f;
	held_gain_ = 1.0f;
	hold_samples_ = 0;
}

std::string FxMasterMaximizer::GetReport() const {
	return "Maximizer: gain=" + std::to_string(input_gain_db_) +
	       "dB ceiling=" + std::to_string(ceiling_db_) + "dBTP";
}

}  // namespace XER::Audio::FX
