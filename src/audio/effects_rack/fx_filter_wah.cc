#include "fx_filter_wah.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
}

FxFilterWah::FxFilterWah() = default;
FxFilterWah::~FxFilterWah() = default;

bool FxFilterWah::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	return true;
}

void FxFilterWah::SetDrive(Drive drive) { drive_ = drive; }
void FxFilterWah::SetPedalPosition(float pos) { pedal_ = std::clamp(pos, 0.0f, 1.0f); }
void FxFilterWah::SetLfoRateHz(float hz) { lfo_hz_ = std::clamp(hz, 0.05f, 15.0f); }
void FxFilterWah::SetEnvelopeSensitivity(float sens) { sensitivity_ = std::clamp(sens, 0.0f, 1.0f); }
void FxFilterWah::SetResonance(float resonance) { resonance_ = std::clamp(resonance, 0.0f, 0.98f); }

void FxFilterWah::SetRangeHz(float low_hz, float high_hz) {
	low_hz_ = std::clamp(low_hz, 40.0f, 2000.0f);
	high_hz_ = std::clamp(high_hz, low_hz_ * 1.5f, sample_rate_ * 0.4f);
}

void FxFilterWah::SetMix(float wet) { mix_ = std::clamp(wet, 0.0f, 1.0f); }

bool FxFilterWah::ProcessBlock(const float* input, size_t frame_count, float* output) {
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const double lfo_step = static_cast<double>(lfo_hz_) * kTwoPi / sample_rate_;
	const float env_attack = std::exp(-1.0f / (0.004f * sample_rate_));
	const float env_release = std::exp(-1.0f / (0.060f * sample_rate_));
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float sample = input[i];

		// Control source: pedal / lfo / envelope follower.
		float control = pedal_;
		if (drive_ == Drive::LFO) {
			control = 0.5f - 0.5f * std::cos(static_cast<float>(lfo_phase_));
		} else if (drive_ == Drive::ENVELOPE) {
			const float abs_sample = std::abs(sample);
			const float coeff = abs_sample > env_ ? env_attack : env_release;
			env_ = coeff * env_ + (1.0f - coeff) * abs_sample;
			// Envelopes spend most time low — expand the upper region so
			// normal playing spans the sweep.
			control = std::clamp(env_ * (1.0f + sensitivity_ * 4.0f), 0.0f, 1.0f);
		}

		// Frequency sweep is exponential — equal control travel per
		// octave, like the pedal pots of the analog units.
		const float hz = low_hz_ * std::pow(high_hz_ / low_hz_, control);

		// Chamberlin state-variable filter. The damping coefficient is
		// 2*(1-resonance); the band-pass output is the classic wah voice.
		const float f = 2.0f * std::sin(kPi * std::min(hz, sample_rate_ * 0.45f) / sample_rate_);
		const float damp = 2.0f * (1.0f - resonance_) + 0.05f;

		svf_low_ += f * svf_band_;
		const float high = sample - svf_low_ - damp * svf_band_;
		svf_band_ += f * high;
		const float band = svf_band_;

		output[i] = sample * dry + band * mix_;

		lfo_phase_ += lfo_step;
		if (lfo_phase_ >= kTwoPi) {
			lfo_phase_ -= kTwoPi;
		}
	}
	return true;
}

void FxFilterWah::Reset() {
	svf_low_ = svf_band_ = 0.0f;
	lfo_phase_ = 0.0;
	env_ = 0.0f;
}

std::string FxFilterWah::GetReport() const {
	return "Wah: range=" + std::to_string(low_hz_) + "-" + std::to_string(high_hz_) +
		"Hz res=" + std::to_string(resonance_);
}

}  // namespace XER::Audio::FX
