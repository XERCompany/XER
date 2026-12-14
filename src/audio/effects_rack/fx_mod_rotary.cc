#include "fx_mod_rotary.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
}

FxModRotary::FxModRotary() = default;
FxModRotary::~FxModRotary() = default;

bool FxModRotary::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	// Doppler swing needs only a few ms of delay — a 20 ms line is far
	// beyond the physical horn radius.
	const size_t capacity = static_cast<size_t>(sample_rate_ * 0.02) + 4u;
	return doppler_l_.Initialize(capacity) && doppler_r_.Initialize(capacity);
}

void FxModRotary::SetSpeedHz(float hz) {
	target_rate_hz_ = std::clamp(hz, 0.1f, 10.0f);
}

void FxModRotary::SetDepth(float depth) {
	depth_ = std::clamp(depth, 0.0f, 1.0f);
}

void FxModRotary::SetStereoWidth(float width) {
	width_ = std::clamp(width, 0.0f, 1.0f);
}

void FxModRotary::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxModRotary::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	// The hardware takes seconds to change speed — belt and inertia.
	// ~1.5 s acceleration toward the target rate.
	const float rate_slew = 1.0f - std::exp(-1.0f / (1.5f * sample_rate_));
	// Doppler: the horn radius maps to a delay swing. 3 ms at full depth
	// is in the right ballpark for the classic cabinets at 48 kHz.
	const float max_delay = 0.003f * sample_rate_;
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		current_rate_hz_ += (target_rate_hz_ - current_rate_hz_) * rate_slew;
		phase_ += static_cast<double>(current_rate_hz_) * kTwoPi / sample_rate_;
		if (phase_ >= kTwoPi) {
			phase_ -= kTwoPi;
		}

		const float s = std::sin(static_cast<float>(phase_));
		const float c = std::cos(static_cast<float>(phase_));

		// Delay modulation anti-phase between mics: when the horn moves
		// toward the left mic it recedes from the right one.
		// Delay modulation: with full width the mics are anti-phase (horn
		// approaches one while receding from the other); at zero width
		// both mics see the same modulation — a mono rotary.
		const float mod_depth = max_delay * depth_;
		const float common = mod_depth * s * (1.0f - width_);
		const float delay_l = max_delay + common + mod_depth * s * width_;
		const float delay_r = max_delay + common - mod_depth * s * width_;

		const float mono = 0.5f * (input[i * 2] + input[i * 2 + 1]);
		float out_l = doppler_l_.ProcessFractional(mono, std::max(delay_l, 1.0f));
		float out_r = doppler_r_.ProcessFractional(mono, std::max(delay_r, 1.0f));

		// Amplitude modulation from the horn's beaming — same phase
		// relationship as the doppler shift but independent scaling.
		const float am_l = 1.0f - depth_ * 0.4f + depth_ * 0.4f * c;
		const float am_r = 1.0f - depth_ * 0.4f - depth_ * 0.4f * c;
		out_l *= am_l;
		out_r *= am_r;

		output[i * 2] = input[i * 2] * dry + out_l * mix_;
		output[i * 2 + 1] = input[i * 2 + 1] * dry + out_r * mix_;
	}
	return true;
}

void FxModRotary::Reset() {
	doppler_l_.Reset();
	doppler_r_.Reset();
	phase_ = 0.0;
}

std::string FxModRotary::GetReport() const {
	return "Rotary: speed=" + std::to_string(current_rate_hz_) + "Hz depth=" +
		std::to_string(depth_);
}

}  // namespace XER::Audio::FX
