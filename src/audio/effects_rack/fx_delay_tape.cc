#include "fx_delay_tape.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr double kTwoPi = 2.0 * 3.14159265358979323846;
}

FxDelayTape::FxDelayTape() = default;
FxDelayTape::~FxDelayTape() = default;

bool FxDelayTape::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	// Two seconds of tape — the classic loop lengths plus modulation
	// headroom for pitch wobble both directions.
	if (!line_.Initialize(static_cast<size_t>(sample_rate * 2.0f))) {
		return false;
	}
	return true;
}

void FxDelayTape::SetDelayMs(float ms) {
	delay_ms_ = std::clamp(ms, 10.0f, 1800.0f);
}
void FxDelayTape::SetFeedback(float feedback) {
	feedback_ = std::clamp(feedback, 0.0f, 1.2f);
}
void FxDelayTape::SetSaturation(float amount) {
	saturation_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxDelayTape::SetWow(float depth) {
	wow_ = std::clamp(depth, 0.0f, 1.0f);
}
void FxDelayTape::SetFlutter(float depth) {
	flutter_ = std::clamp(depth, 0.0f, 1.0f);
}
void FxDelayTape::SetAge(float age) {
	age_ = std::clamp(age, 0.0f, 1.0f);
}
void FxDelayTape::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxDelayTape::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float base_delay = delay_ms_ * 0.001f * sample_rate_;
	// Wow/flutter as delay-time wobble in samples. Depths are scaled so
	// full wow swings the read head by ~1.5 ms — close to the audible
	// pitch drift of a worn transport at echo rates — flutter by ~0.4 ms.
	const float wow_amp = wow_ * 0.0015f * sample_rate_;
	const float flutter_amp = flutter_ * 0.0004f * sample_rate_;
	const double wow_step = kTwoPi * 1.0 / sample_rate_;     // ~1 Hz capstan
	const double flutter_step = kTwoPi * 8.5 / sample_rate_; // ~8.5 Hz roller
	// Loop darkening coefficient: aged tape loses top octave fast.
	// One-pole low-pass alpha mapped 0.5 (new) down to 0.05 (worn).
	const float lp_alpha = 0.5f - age_ * 0.45f;
	// Saturation drive inside the loop.
	const float drive = 1.0f + saturation_ * 3.0f;
	const float norm = std::tanh(drive);
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		// Read head drifts with both mechanical periodicities.
		const float wobble = wow_amp * std::sin(static_cast<float>(wow_phase_)) +
		                     flutter_amp * std::sin(static_cast<float>(flutter_phase_));
		wow_phase_ += wow_step;
		if (wow_phase_ >= kTwoPi) wow_phase_ -= kTwoPi;
		flutter_phase_ += flutter_step;
		if (flutter_phase_ >= kTwoPi) flutter_phase_ -= kTwoPi;

		const float read_delay = std::clamp(base_delay + wobble, 1.0f, base_delay + wow_amp + flutter_amp + 4.0f);
		const float echoed = line_.ReadFractional(read_delay);

		// Loop path: darken, saturate, feed back. The written sample is
		// input plus processed echo — tape records the sum, which is why
		// repeats compress progressively in the hardware.
		loop_lp_state_ += lp_alpha * (echoed - loop_lp_state_);
		float looped = loop_lp_state_;
		if (saturation_ > 0.0f) {
			looped = std::tanh(looped * drive) / norm;
		}
		line_.Write(input[i] + looped * feedback_);

		output[i] = input[i] * dry + echoed * mix_;
		last_read_ = echoed;
	}
	return true;
}

void FxDelayTape::Reset() {
	line_.Reset();
	loop_lp_state_ = 0.0f;
	wow_phase_ = 0.0;
	flutter_phase_ = 0.0;
	last_read_ = 0.0f;
}

std::string FxDelayTape::GetReport() const {
	return "TapeEcho: delay=" + std::to_string(delay_ms_) +
	       "ms fb=" + std::to_string(feedback_);
}

}  // namespace XER::Audio::FX
