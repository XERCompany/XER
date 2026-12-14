#include "fx_mod_tremolo.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
}

FxModTremolo::FxModTremolo() = default;
FxModTremolo::~FxModTremolo() = default;

bool FxModTremolo::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	return true;
}

void FxModTremolo::SetRateHz(float rate_hz) {
	rate_hz_ = std::clamp(rate_hz, 0.01f, 20.0f);
}

void FxModTremolo::SetDepth(float depth) {
	depth_ = std::clamp(depth, 0.0f, 1.0f);
}

void FxModTremolo::SetShape(Shape shape) {
	shape_ = shape;
}

void FxModTremolo::SetSymmetry(float symmetry) {
	symmetry_ = std::clamp(symmetry, -1.0f, 1.0f);
}

void FxModTremolo::SetStereoSpreadDeg(float degrees) {
	spread_rad_ = std::clamp(degrees, 0.0f, 360.0f) * kPi / 180.0f;
}

void FxModTremolo::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

// Unipolar LFO output in [0, 1]. Symmetry skews the phase within the
// cycle, the classic "pulse width" of tremolo waveforms.
float FxModTremolo::LfoValue(float phase) const {
	float p = phase / kTwoPi;  // cycles
	p -= std::floor(p);

	if (symmetry_ != 0.0f) {
		// Piecewise-linear phase warp: compress one half of the cycle,
		// stretch the other, pivoting at the midpoint.
		const float pivot = 0.5f + symmetry_ * 0.45f;
		if (p < pivot) {
			p = 0.5f * p / std::max(pivot, 1e-4f);
		} else {
			p = 0.5f + 0.5f * (p - pivot) / std::max(1.0f - pivot, 1e-4f);
		}
	}

	switch (shape_) {
	case Shape::TRIANGLE:
		return p < 0.5f ? 2.0f * p : 2.0f - 2.0f * p;
	case Shape::SQUARE: {
		// Soft-edged square: a sine driven hard is click-free and close
		// enough to the optical-tremolo shape of the hardware units.
		const float s = std::sin(kTwoPi * p) * 4.0f;
		return 0.5f + 0.5f * std::clamp(s, -1.0f, 1.0f);
	}
	case Shape::RAMP:
		return p;
	case Shape::SINE:
	default:
		return 0.5f - 0.5f * std::cos(kTwoPi * p);
	}
}

bool FxModTremolo::ProcessBlock(const float* input, size_t frame_count, float* output, int channels) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr || channels < 1) {
		return false;
	}
	const double phase_step = static_cast<double>(rate_hz_) * kTwoPi / sample_rate_;
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float lfo_l = LfoValue(static_cast<float>(phase_));
		float gain_l = 1.0f - depth_ + depth_ * lfo_l;
		float gain_r = gain_l;

		if (channels == 2) {
			const float lfo_r = LfoValue(static_cast<float>(phase_) + spread_rad_);
			gain_r = 1.0f - depth_ + depth_ * lfo_r;
		}

		output[i * channels] = input[i * channels] * (dry + mix_ * gain_l);
		if (channels == 2) {
			output[i * channels + 1] = input[i * channels + 1] * (dry + mix_ * gain_r);
		}

		phase_ += phase_step;
		if (phase_ >= kTwoPi) {
			phase_ -= kTwoPi;
		}
	}
	return true;
}

void FxModTremolo::Reset() {
	phase_ = 0.0;
}

std::string FxModTremolo::GetReport() const {
	return "Tremolo: rate=" + std::to_string(rate_hz_) + "Hz depth=" +
		std::to_string(depth_);
}

}  // namespace XER::Audio::FX
