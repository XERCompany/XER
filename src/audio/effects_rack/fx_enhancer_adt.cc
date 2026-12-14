#include "fx_enhancer_adt.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;
}

FxEnhancerAdt::FxEnhancerAdt() = default;
FxEnhancerAdt::~FxEnhancerAdt() = default;

bool FxEnhancerAdt::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) return false;
	sample_rate_ = sample_rate;
	// 40 ms covers the deepest separation plus modulation swing.
	delay_line_.Initialize(static_cast<size_t>(0.040f * sample_rate) + 4);
	return true;
}

void FxEnhancerAdt::SetDelayMs(float ms) {
	delay_ms_ = std::clamp(ms, 4.0f, 30.0f);
}
void FxEnhancerAdt::SetVarispeed(float amt) {
	varispeed_ = std::clamp(amt, 0.0f, 1.0f);
}
void FxEnhancerAdt::SetRate(float hz) {
	rate_hz_ = std::clamp(hz, 0.05f, 1.0f);
}
void FxEnhancerAdt::SetSeparation(float sep) {
	separation_ = std::clamp(sep, 0.0f, 1.0f);
}
void FxEnhancerAdt::SetMix(float wet) { mix_ = std::clamp(wet, 0.0f, 1.0f); }

// Shared core: computes the modulated doubled signal for one frame.
// The modulation swing sits at +/- delay_ms * varispeed * 0.4 around
// the center — deep enough to detune noticeably, shallow enough to
// stay inside the fusion window.
static inline float ComputeDelayMod(float center_samples, float swing_samples,
                                    float primary, float secondary) {
	// Two incommensurate triangle-ish drifts: the second at 1.37x the
	// first reads as irregular hand-on-dial motion rather than a
	// metronomic LFO.
	const float drift =
		0.65f * std::sin(primary) + 0.35f * std::sin(secondary);
	return center_samples + swing_samples * drift;
}

bool FxEnhancerAdt::ProcessBlock(const float* input, size_t frame_count,
                                 float* output) {
	if (input == nullptr || output == nullptr) return false;
	const DSP::DenormalGuard denormal_guard_;

	const float center = delay_ms_ * 0.001f * sample_rate_;
	const float swing = center * varispeed_ * 0.4f;
	const double step_primary =
		static_cast<double>(rate_hz_) * kTwoPi / sample_rate_;
	const double step_secondary = step_primary * 1.37;

	for (size_t i = 0; i < frame_count; ++i) {
		delay_line_.Write(input[i]);
		const float mod = ComputeDelayMod(center, swing,
		                                  static_cast<float>(phase_primary_),
		                                  static_cast<float>(phase_secondary_));
		const float doubled = delay_line_.ReadFractional(mod);
		output[i] = input[i] * (1.0f - mix_) + doubled * mix_;

		phase_primary_ += step_primary;
		phase_secondary_ += step_secondary;
		if (phase_primary_ >= kTwoPi) phase_primary_ -= kTwoPi;
		if (phase_secondary_ >= kTwoPi) phase_secondary_ -= kTwoPi;
	}
	return true;
}

bool FxEnhancerAdt::ProcessBlockStereo(const float* input, size_t frame_count,
                                       float* output_left, float* output_right) {
	if (input == nullptr || output_left == nullptr || output_right == nullptr) {
		return false;
	}
	if (separation_ < 0.01f) {
		// Mono blend in both channels.
		const bool ok = ProcessBlock(input, frame_count, output_left);
		std::copy(output_left, output_left + frame_count, output_right);
		return ok;
	}
	const DSP::DenormalGuard denormal_guard_;

	const float center = delay_ms_ * 0.001f * sample_rate_;
	const float swing = center * varispeed_ * 0.4f;
	const double step_primary =
		static_cast<double>(rate_hz_) * kTwoPi / sample_rate_;
	const double step_secondary = step_primary * 1.37;
	// Haas-style width: dry leans left, the double leans right, scaled
	// by separation. Levels stay mono-compatible because correlation
	// inside the fusion window keeps the sum coherent.
	const float dry_pan = 1.0f - separation_ * 0.3f;
	const float wet_pan = 0.5f + separation_ * 0.5f;

	for (size_t i = 0; i < frame_count; ++i) {
		delay_line_.Write(input[i]);
		const float mod = ComputeDelayMod(center, swing,
		                                  static_cast<float>(phase_primary_),
		                                  static_cast<float>(phase_secondary_));
		const float doubled = delay_line_.ReadFractional(mod);

		output_left[i] =
			input[i] * (1.0f - mix_) * dry_pan + doubled * mix_ * (1.0f - wet_pan + 0.5f);
		output_right[i] =
			input[i] * (1.0f - mix_) * (1.0f - dry_pan + 0.3f) + doubled * mix_ * wet_pan;

		phase_primary_ += step_primary;
		phase_secondary_ += step_secondary;
		if (phase_primary_ >= kTwoPi) phase_primary_ -= kTwoPi;
		if (phase_secondary_ >= kTwoPi) phase_secondary_ -= kTwoPi;
	}
	return true;
}

void FxEnhancerAdt::Reset() {
	phase_primary_ = 0.0;
	phase_secondary_ = 0.0;
}

std::string FxEnhancerAdt::GetReport() const {
	return "ADT: " + std::to_string(delay_ms_) + "ms varispeed=" +
		std::to_string(varispeed_);
}

} // namespace XER::Audio::FX
