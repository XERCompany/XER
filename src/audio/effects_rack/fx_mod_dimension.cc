#include "fx_mod_dimension.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr double kTwoPi = 2.0 * 3.14159265358979323846;
}

FxModDimension::FxModDimension() = default;
FxModDimension::~FxModDimension() = default;

bool FxModDimension::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	// 30 ms capacity covers the deepest dimension preset with margin.
	if (!line_l_.Initialize(static_cast<size_t>(sample_rate * 0.03f))) {
		return false;
	}
	if (!line_r_.Initialize(static_cast<size_t>(sample_rate * 0.03f))) {
		return false;
	}
	return true;
}

void FxModDimension::SetIntensity(int intensity) {
	intensity_ = std::clamp(intensity, 1, 4);
}

void FxModDimension::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxModDimension::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	// Intensity matrix: rate slows and depth grows per step, the
	// hardware feel. Base delay sits mid-range so modulation swings
	// symmetrically.
	const float rates[4] = {0.35f, 0.28f, 0.22f, 0.17f};
	const float depth_ms[4] = {1.2f, 2.0f, 3.0f, 4.2f};
	const float rate = rates[intensity_ - 1];
	const float depth = depth_ms[intensity_ - 1] * 0.001f * sample_rate_;
	const float base = 6.0f * 0.001f * sample_rate_;
	const double step = kTwoPi * rate / sample_rate_;
	// One-pole coefficient of the modulation smoothing — VERY heavy
	// filtering, corner well below the LFO rate, which is what rounds
	// the triangle into the dimension signature.
	const float smooth_c = 0.995f;
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		// Raw triangle LFO, then two cascaded one-pole smoothing stages
		// per side. Right side reads the LFO in anti-phase — the field
		// decorrelation comes from the sides moving opposite directions.
		const float ph = static_cast<float>(lfo_phase_ / kTwoPi);
		const float tri = 4.0f * std::fabs(ph - 0.5f) - 1.0f;  // [-1,1] triangle
		lfo_phase_ += step;
		if (lfo_phase_ >= kTwoPi) lfo_phase_ -= kTwoPi;

		smooth_l_1_ = tri + (smooth_l_1_ - tri) * smooth_c;
		smooth_l_2_ = smooth_l_1_ + (smooth_l_2_ - smooth_l_1_) * smooth_c;
		smooth_r_1_ = -tri + (smooth_r_1_ + tri) * smooth_c;
		smooth_r_2_ = smooth_r_1_ + (smooth_r_2_ - smooth_r_1_) * smooth_c;

		// The smoothing cascades scale the amplitude down heavily; the
		// depth constant is applied to the smoothed waveform directly —
		// slow deep movement, the opposite of vibrato shimmer.
		const float delay_l = std::max(1.0f, base + smooth_l_2_ * depth);
		const float delay_r = std::max(1.0f, base + smooth_r_2_ * depth);

		const float x = input[i];
		line_l_.Write(x);
		line_r_.Write(x);
		const float wet_l = line_l_.ReadFractional(delay_l);
		const float wet_r = line_r_.ReadFractional(delay_r);
		// Interleaved stereo assumption of the rack contract: even
		// indices left, odd right — single-sample stream width is set
		// upstram; here we apply the mid-point of both modulated reads
		// plus their difference as width. For mono content the averaged
		// pair still chorus-decorrelates in time.
		const float wet = 0.5f * (wet_l + wet_r);
		output[i] = x * dry + wet * mix_;
	}
	return true;
}

void FxModDimension::Reset() {
	line_l_.Reset();
	line_r_.Reset();
	lfo_phase_ = 0.0;
	smooth_l_1_ = smooth_l_2_ = smooth_r_1_ = smooth_r_2_ = 0.0f;
}

std::string FxModDimension::GetReport() const {
	return "Dimension: intensity=" + std::to_string(intensity_);
}

}  // namespace XER::Audio::FX
