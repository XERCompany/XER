#include "fx_stereo_widener.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

FxStereoWidener::FxStereoWidener() = default;
FxStereoWidener::~FxStereoWidener() = default;

bool FxStereoWidener::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	SetBassMonoHz(bass_mono_hz_);
	return true;
}

void FxStereoWidener::SetWidth(float width) {
	width_ = std::clamp(width, 0.0f, 2.0f);
}

void FxStereoWidener::SetRotationDeg(float degrees) {
	rotation_rad_ = std::clamp(degrees, -90.0f, 90.0f) * kPi / 180.0f;
}

void FxStereoWidener::SetBassMonoHz(float hz) {
	bass_mono_hz_ = std::clamp(hz, 0.0f, 500.0f);
	if (bass_mono_hz_ > 0.0f) {
		bass_coeff_ = 1.0f - std::exp(-2.0f * kPi * bass_mono_hz_ / sample_rate_);
	} else {
		bass_coeff_ = 0.0f;
	}
}

void FxStereoWidener::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxStereoWidener::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float cosr = std::cos(rotation_rad_);
	const float sinr = std::sin(rotation_rad_);
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float in_l = input[i * 2];
		const float in_r = input[i * 2 + 1];

		float mid = 0.5f * (in_l + in_r);
		float side = 0.5f * (in_l - in_r);

		// Bass mono management: extract the low-frequency part of the
		// side channel and remove it — bass becomes correlated (mono)
		// below the crossover while the rest of the spectrum keeps width.
		if (bass_coeff_ > 0.0f) {
			// Filter the side component's low band via the channel pair.
			// A one-pole split is phase-aligned enough for the purpose:
			// both channels see identical filtering in the mid path.
			float low_l = (bass_lp_l_ += bass_coeff_ * (in_l - bass_lp_l_));
			float low_r = (bass_lp_r_ += bass_coeff_ * (in_r - bass_lp_r_));
			const float low_side = 0.5f * (low_l - low_r);
			side -= low_side;  // remove low-frequency side content
		}

		side *= width_;

		// Rotation in the mid/side plane is exactly a Givens rotation —
		// rotating there rotates the perceived stereo field.
		if (rotation_rad_ != 0.0f) {
			const float m2 = mid * cosr - side * sinr;
			const float s2 = mid * sinr + side * cosr;
			mid = m2;
			side = s2;
		}

		const float out_l = mid + side;
		const float out_r = mid - side;
		output[i * 2] = in_l * dry + out_l * mix_;
		output[i * 2 + 1] = in_r * dry + out_r * mix_;
	}
	return true;
}

void FxStereoWidener::Reset() {
	bass_lp_l_ = bass_lp_r_ = 0.0f;
}

std::string FxStereoWidener::GetReport() const {
	return "StereoWidener: width=" + std::to_string(width_) +
		" rot=" + std::to_string(rotation_rad_ * 180.0f / kPi) +
		"deg bassmono=" + std::to_string(bass_mono_hz_) + "Hz";
}

}  // namespace XER::Audio::FX
