#include "fx_freq_shifter.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kTwoPi = 2.0f * 3.14159265358979323846f;
}

FxFreqShifter::FxFreqShifter() = default;
FxFreqShifter::~FxFreqShifter() = default;

bool FxFreqShifter::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	ConfigureLattice();
	return true;
}

// Pole positions of the classic 4-stage Hilbert allpass pair (from the
// literature: values chosen for minimal phase error across 20 Hz-20 kHz
// at 44.1 kHz, rescaled here to the running sample rate). The pair's
// phase DIFFERENCE approximates 90 degrees; each branch alone is just an
// allpass.
void FxFreqShifter::ConfigureLattice() {
	// Reference poles at 44.1 kHz.
	const float poles_i[4] = {0.6923878f, 0.9360654322959f, 0.9882295226860f, 0.9987488452737f};
	const float poles_q[4] = {0.4021921162426f, 0.8561710882420f, 0.9722909545651f, 0.9952884791278f};
	const float scale = 44100.0f / sample_rate_;
	for (int i = 0; i < kStages; ++i) {
		// Warp the pole radii for other sample rates: the allpass
		// coefficient a relates to the cutoff frequency, so rescale
		// toward the unit circle as the rate rises.
		chain_i_[i].a = std::clamp(1.0f - (1.0f - poles_i[i]) * scale, 0.01f, 0.9999f);
		chain_q_[i].a = std::clamp(1.0f - (1.0f - poles_q[i]) * scale, 0.01f, 0.9999f);
	}
}

void FxFreqShifter::SetShiftHz(float hz) {
	shift_hz_ = std::clamp(hz, -sample_rate_ * 0.45f, sample_rate_ * 0.45f);
}

void FxFreqShifter::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxFreqShifter::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const double step = static_cast<double>(shift_hz_) * kTwoPi / sample_rate_;
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		float vi = input[i];
		float vq = input[i];
		for (int stage = 0; stage < kStages; ++stage) {
			vi = chain_i_[stage].Process(vi);
			vq = chain_q_[stage].Process(vq);
		}

		const float cosv = std::cos(static_cast<float>(phase_));
		const float sinv = std::sin(static_cast<float>(phase_));
		// Single-sideband sum — positive shift; the sign flip of the
		// sine term carries the downward direction inside negative shifts.
		const float shifted = vi * cosv - vq * sinv;
		output[i] = input[i] * dry + shifted * mix_;

		phase_ += step;
		if (phase_ >= kTwoPi) {
			phase_ -= kTwoPi;
		} else if (phase_ <= -kTwoPi) {
			phase_ += kTwoPi;
		}
	}
	return true;
}

void FxFreqShifter::Reset() {
	phase_ = 0.0;
	for (int i = 0; i < kStages; ++i) {
		chain_i_[i].Reset();
		chain_q_[i].Reset();
	}
}

std::string FxFreqShifter::GetReport() const {
	return "FreqShifter: shift=" + std::to_string(shift_hz_) + "Hz";
}

}  // namespace XER::Audio::FX
