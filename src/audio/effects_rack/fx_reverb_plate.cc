#include "fx_reverb_plate.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

// Dattorro's plate time constants scaled to the running sample rate —
// the paper's values at 29761 Hz; scaling by the ratio keeps the decay
// character independent of the host rate.
constexpr float kRefRate = 29761.0f;

size_t Scale(float samples_29761, float rate) {
	return static_cast<size_t>(samples_29761 * rate / kRefRate) + 1u;
}
}  // namespace

void FxReverbPlate::AllpassCell::Init(size_t samples, float g) {
	line.Initialize(samples + 4u);
	nominal_delay = samples;
	coeff = g;
}

// Canonical allpass: y[n] = -g*x[n] + v[n-D] with v[n] = x[n] + g*y[n],
// which expands to the textbook form y[n] = -g*x[n] + x[n-D] + g*y[n-D].
// The read must complete before the write of the same sample — the split
// access API exists precisely for this feedback-around-the-element case.
float FxReverbPlate::AllpassCell::Process(float x, float delay_samples) {
	const float delayed = line.ReadFractional(delay_samples);
	const float y = delayed - coeff * x;
	line.Write(x + coeff * y);
	return y;
}

FxReverbPlate::FxReverbPlate() = default;
FxReverbPlate::~FxReverbPlate() = default;

bool FxReverbPlate::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;

	// Pre-delay up to 250 ms.
	predelay_.Initialize(static_cast<size_t>(sample_rate_ * 0.25f) + 4u);

	// Input diffusion chain — the paper's four allpasses, scaled.
	const size_t in_sizes[4] = {Scale(142.0f, sample_rate_), Scale(107.0f, sample_rate_),
		Scale(379.0f, sample_rate_), Scale(277.0f, sample_rate_)};
	for (int i = 0; i < 4; ++i) {
		input_diffusers_[static_cast<size_t>(i)].Init(in_sizes[i], 0.75f);
	}

	// Tank elements (paper values): modulated allpasses 672/908 samples,
	// fixed allpasses 1800/2656 (wait — those are the second allpass
	// delays), and the tank delay lines 4453/3720 + 4217/2656 samples.
	tank_ap_l1_.Init(Scale(672.0f, sample_rate_), 0.7f);
	tank_ap_r1_.Init(Scale(908.0f, sample_rate_), 0.7f);
	tank_ap_l2_.Init(Scale(1800.0f, sample_rate_), 0.5f);
	tank_ap_r2_.Init(Scale(2656.0f, sample_rate_), 0.5f);
	tank_delay_l1_.Initialize(Scale(4453.0f, sample_rate_) + 4u);
	tank_delay_r1_.Initialize(Scale(4217.0f, sample_rate_) + 4u);
	tank_delay_l2_.Initialize(Scale(3720.0f, sample_rate_) + 4u);
	tank_delay_r2_.Initialize(Scale(2656.0f, sample_rate_) + 4u);

	damp_coeff_ = std::exp(-2.0f * kPi * damping_hz_ / sample_rate_);
	initialized_ = true;
	return true;
}

void FxReverbPlate::SetDecayTime(float seconds) {
	// Map the seconds request to a loop feedback gain. Beyond ~5 s the
	// loop approaches instability — clamp the gain, not the request.
	const float s = std::clamp(seconds, 0.1f, 20.0f);
	decay_ = std::clamp(1.0f - 0.5f / s, 0.0f, 0.98f);
}

void FxReverbPlate::SetDampingHz(float hz) {
	damping_hz_ = std::clamp(hz, 500.0f, sample_rate_ * 0.45f);
	damp_coeff_ = std::exp(-2.0f * kPi * damping_hz_ / sample_rate_);
}

void FxReverbPlate::SetPredelayMs(float ms) {
	predelay_samples_ = std::clamp(ms * 0.001f * sample_rate_, 0.0f, sample_rate_ * 0.24f);
}

void FxReverbPlate::SetDiffusion(float amount) {
	diffusion_ = std::clamp(amount, 0.0f, 1.0f);
}

void FxReverbPlate::SetModulationDepth(float depth) {
	mod_depth_ = std::clamp(depth, 0.0f, 1.0f);
}

void FxReverbPlate::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxReverbPlate::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr || !initialized_) {
		return false;
	}
	const float dry = 1.0f - mix_;
	const float in_diff_g = 0.75f * diffusion_ + 0.05f;
	const double mod_step = 0.8 * kTwoPi / sample_rate_;  // ~0.8 Hz chorus in the tank
	const float mod_samples = 8.0f * mod_depth_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float mono = 0.5f * (input[i * 2] + input[i * 2 + 1]);

		// Pre-delay, then input diffusion cascade.
		float x = predelay_.ProcessFractional(mono, std::max(predelay_samples_, 1.0f));
		for (auto& cell : input_diffusers_) {
			cell.coeff = in_diff_g;
			x = cell.Process(x, static_cast<float>(cell.nominal_delay));
		}

		// Modulated allpass times drift slowly — the modulation kills the
		// metallic ringing the static tank would otherwise build up.
		mod_phase_ += mod_step;
		if (mod_phase_ >= kTwoPi) {
			mod_phase_ -= kTwoPi;
		}
		const float mod = std::sin(static_cast<float>(mod_phase_)) * mod_samples;

		// Tank iteration. The figure-of-eight: each side's output feeds
		// the other side's input, both plus the diffused input x.
		const float in_l = x + tank_r_ * decay_;
		const float in_r = x + tank_l_ * decay_;

		// Left loop: modulated AP -> delay+damping -> fixed AP -> delay.
		float l = tank_ap_l1_.Process(in_l, static_cast<float>(tank_ap_l1_.nominal_delay) + mod);
		l = tank_delay_l1_.ProcessFractional(l, static_cast<float>(tank_delay_l1_.GetMaxDelaySamples() - 4));
		damp_state_l1_ = damp_coeff_ * damp_state_l1_ + (1.0f - damp_coeff_) * l;
		l = damp_state_l1_ * decay_;
		l = tank_ap_l2_.Process(l, static_cast<float>(tank_ap_l2_.nominal_delay));
		l = tank_delay_l2_.ProcessFractional(l, static_cast<float>(tank_delay_l2_.GetMaxDelaySamples() - 4));
		tank_l_ = l;

		float r = tank_ap_r1_.Process(in_r, static_cast<float>(tank_ap_r1_.nominal_delay) - mod);
		r = tank_delay_r1_.ProcessFractional(r, static_cast<float>(tank_delay_r1_.GetMaxDelaySamples() - 4));
		damp_state_r1_ = damp_coeff_ * damp_state_r1_ + (1.0f - damp_coeff_) * r;
		r = damp_state_r1_ * decay_;
		r = tank_ap_r2_.Process(r, static_cast<float>(tank_ap_r2_.nominal_delay));
		r = tank_delay_r2_.ProcessFractional(r, static_cast<float>(tank_delay_r2_.GetMaxDelaySamples() - 4));
		tank_r_ = r;

		// Simplified stereo output matrix: opposite-phase mixes of the
		// two tank rails decorrelate the channels.
		const float wet_l = 0.7f * tank_l_ + 0.3f * damp_state_r1_;
		const float wet_r = 0.7f * tank_r_ - 0.3f * damp_state_l1_;

		output[i * 2] = input[i * 2] * dry + wet_l * mix_;
		output[i * 2 + 1] = input[i * 2 + 1] * dry + wet_r * mix_;
	}
	return true;
}

void FxReverbPlate::Reset() {
	predelay_.Reset();
	for (auto& cell : input_diffusers_) {
		cell.line.Reset();
	}
	tank_ap_l1_.line.Reset();
	tank_ap_l2_.line.Reset();
	tank_ap_r1_.line.Reset();
	tank_ap_r2_.line.Reset();
	tank_delay_l1_.Reset();
	tank_delay_l2_.Reset();
	tank_delay_r1_.Reset();
	tank_delay_r2_.Reset();
	damp_state_l1_ = damp_state_l2_ = damp_state_r1_ = damp_state_r2_ = 0.0f;
	tank_l_ = tank_r_ = 0.0f;
}

std::string FxReverbPlate::GetReport() const {
	return "PlateReverb: decay_fb=" + std::to_string(decay_) +
		" damp=" + std::to_string(damping_hz_) + "Hz";
}

}  // namespace XER::Audio::FX
