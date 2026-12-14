#include "fx_mod_ringmod.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kTwoPi = 2.0f * 3.14159265358979323846f;
}

FxModRingmod::FxModRingmod() = default;
FxModRingmod::~FxModRingmod() = default;

bool FxModRingmod::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	return true;
}

void FxModRingmod::SetFrequencyHz(float hz) {
	freq_hz_ = std::clamp(hz, 0.01f, sample_rate_ * 0.45f);
}

void FxModRingmod::SetCarrier(Carrier carrier) {
	carrier_ = carrier;
}

void FxModRingmod::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxModRingmod::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const double step = static_cast<double>(freq_hz_) * kTwoPi / sample_rate_;
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float s = std::sin(static_cast<float>(phase_));
		// Square carrier: sign(sin) is the raw diode-ring sound.
		const float carrier = (carrier_ == Carrier::SQUARE) ? (s >= 0.0f ? 1.0f : -1.0f) : s;
		output[i] = input[i] * dry + input[i] * carrier * mix_;

		phase_ += step;
		if (phase_ >= kTwoPi) {
			phase_ -= kTwoPi;
		}
	}
	return true;
}

void FxModRingmod::Reset() {
	phase_ = 0.0;
}

std::string FxModRingmod::GetReport() const {
	return "RingMod: freq=" + std::to_string(freq_hz_) + "Hz";
}

}  // namespace XER::Audio::FX
