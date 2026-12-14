#pragma once

// Per-sample parameter smoothing for zipper-noise-free automation.
//
// Host automation and UI gestures arrive at block rate or slower;
// applying them directly steps the parameter and produces audible
// zipper noise on continuous controls. The smoother interpolates
// between successive targets so even a single block-rate change becomes
// a click-free ramp. Two rules distilled from plugin-framework practice
// (JUCE SmoothedValue, ASPiK, truce):
//
//   * Never reset the ramp when the target changes — SetTargetValue
//     only redirects the in-flight ramp toward the new goal.
//   * Match the law to the parameter: linear ramps for pan/mix,
//     exponential (one-pole) ramps for gains and frequencies, because
//     constant-rate-per-octave/per-dB movement is what the ear expects.
//
// RT contract: all methods are allocation-free and lock-free; call
// SetTargetValue from the control thread and Read/ReadInto from the
// audio thread — the target exchange uses a simple atomic so a torn
// read converges to either the old or the new target, both benign.

#include <atomic>
#include <cmath>

namespace XER::Audio::DSP {

enum class SmoothingLaw {
	// Constant-rate ramp; right for pan, mix, wet/dry and other
	// perceptually linear parameters.
	Linear,
	// One-pole exponential approach; right for gains in linear units
	// and filter frequencies, where perceived rate should be constant
	// in dB/octave rather than in absolute units.
	Exponential,
};

class SmoothedValue {
public:
	SmoothedValue() = default;

	// Configure at prepare time (control thread, before processing).
	// ramp_seconds is the time for a full-scale transition; short
	// times track control tightly, 10-30 ms is the sweet spot for
	// most continuous parameters.
	void Configure(float sample_rate, float ramp_seconds,
	               SmoothingLaw law, float initial_value) {
		sample_rate_ = sample_rate;
		law_ = law;
		ramp_samples_ =
			static_cast<int>(ramp_seconds * sample_rate) > 0
				? static_cast<int>(ramp_seconds * sample_rate)
				: 1;
		// One-pole coefficient reaching ~63% of the step within the
		// ramp window.
		exp_coeff_ = 1.0f - std::exp(-1.0f / static_cast<float>(ramp_samples_));
		value_ = initial_value;
		target_.store(initial_value, std::memory_order_relaxed);
	}

	// Redirect the in-flight smoothing toward a new target. Never
	// snaps, never restarts the ramp — converges from wherever the
	// smoother currently is.
	void SetTargetValue(float target) {
		target_.store(target, std::memory_order_relaxed);
	}

	// Per-sample read in the audio loop.
	float Read() {
		const float target = target_.load(std::memory_order_relaxed);
		if (law_ == SmoothingLaw::Exponential) {
			value_ += (target - value_) * exp_coeff_;
			// Snap the tail: one-pole approaches asymptotically, and
			// the residual tail both wastes cycles and can decay into
			// the subnormal range.
			if (std::fabs(target - value_) < 1.0e-7f) value_ = target;
		} else {
			const float step =
				(target - value_) / static_cast<float>(ramp_samples_);
			if (std::fabs(target - value_) <= std::fabs(step)) {
				value_ = target;
			} else {
				value_ += step;
			}
		}
		return value_;
	}

	// Block-rate read for parameters consumed once per block; still
	// advances the smoother one step.
	float ReadBlock() { return Read(); }

	float CurrentValue() const { return value_; }

private:
	float sample_rate_ = 48000.0f;
	SmoothingLaw law_ = SmoothingLaw::Linear;
	int ramp_samples_ = 480;
	float exp_coeff_ = 0.002f;
	float value_ = 0.0f;
	std::atomic<float> target_{0.0f};
};

} // namespace XER::Audio::DSP
