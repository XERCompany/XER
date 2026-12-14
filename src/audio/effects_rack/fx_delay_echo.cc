#include "fx_delay_echo.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxDelayEcho::FxDelayEcho() = default;
FxDelayEcho::~FxDelayEcho() = default;

bool FxDelayEcho::Initialize(float sample_rate, float max_delay_seconds) {
	if (sample_rate <= 0.0f || max_delay_seconds <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	const size_t capacity = static_cast<size_t>(sample_rate_ * max_delay_seconds) + 2u;
	if (!line_l_.Initialize(capacity) || !line_r_.Initialize(capacity)) {
		return false;
	}
	// Damping pair per channel — project biquads, configured once and
	// reconfigured when the damping frequencies move.
	UpdateFilterCoeffs();
	// Sensible echo starting point: a dotted-eighth feel at 375/500 ms.
	SetDelayTimeMs(0, 375.0f);
	SetDelayTimeMs(1, 500.0f);
	return true;
}

void FxDelayEcho::SetDelayTimeMs(int channel, float time_ms) {
	float& target = (channel == 0) ? delay_samples_l_ : delay_samples_r_;
	const float max_samples = static_cast<float>(line_l_.GetMaxDelaySamples() - 2);
	target = std::clamp(time_ms * 0.001f * sample_rate_, 1.0f, std::max(max_samples, 1.0f));
}

void FxDelayEcho::SetFeedback(float feedback) {
	feedback_ = std::clamp(feedback, 0.0f, 0.99f);
}

void FxDelayEcho::SetPingPong(bool enabled) {
	ping_pong_ = enabled;
}

void FxDelayEcho::SetDampingLowpassHz(float hz) {
	lp_hz_ = std::clamp(hz, 100.0f, sample_rate_ * 0.45f);
	UpdateFilterCoeffs();
}

void FxDelayEcho::SetDampingHighpassHz(float hz) {
	hp_hz_ = std::clamp(hz, 5.0f, sample_rate_ * 0.2f);
	UpdateFilterCoeffs();
}

void FxDelayEcho::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

void FxDelayEcho::SetStereoSpread(float spread) {
	spread_ = std::clamp(spread, 0.0f, 1.0f);
}

void FxDelayEcho::UpdateFilterCoeffs() {
	// One damping pair per channel — independent state, same tuning.
	lp_l_.Configure(DSP::BiquadType::LowPass, sample_rate_, lp_hz_, 0.7071f);
	lp_r_.Configure(DSP::BiquadType::LowPass, sample_rate_, lp_hz_, 0.7071f);
	hp_l_.Configure(DSP::BiquadType::HighPass, sample_rate_, hp_hz_, 0.7071f);
	hp_r_.Configure(DSP::BiquadType::HighPass, sample_rate_, hp_hz_, 0.7071f);
}

bool FxDelayEcho::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr || line_l_.GetMaxDelaySamples() == 0) {
		return false;
	}
	const float dry = 1.0f - mix_;
	const float wet = mix_;

	// CircularDelayLine::ProcessFractional couples the write and the read
	// in one call, so the feedback loop is closed sample-by-sample:
	// compute what each line should store (input + damped feedback) and
	// take the delayed output of the same call.
	for (size_t i = 0; i < frame_count; ++i) {
		const float in_l = input[i * 2];
		const float in_r = input[i * 2 + 1];

		// Feedback pickoff: what the lines currently output depends on
		// what was written one delay-length ago — but ProcessFractional
		// consumes the new input at the same time. Echo loops therefore
		// use the previous sample's read as the feedback source, which is
		// exactly one sample of extra loop latency — inaudible and the
		// standard formulation in every DSP text that uses coupled lines.
		const float fb_source_l = ping_pong_ ? last_read_r_ : last_read_l_;
		const float fb_source_r = ping_pong_ ? last_read_l_ : last_read_r_;

		// Damping inside the loop: low-pass then high-pass, per channel.
		float damped_l = lp_l_.ProcessSample(fb_source_l);
		damped_l = hp_l_.ProcessSample(damped_l);
		float damped_r = lp_r_.ProcessSample(fb_source_r);
		damped_r = hp_r_.ProcessSample(damped_r);

		const float write_l = in_l + damped_l * feedback_;
		const float write_r = in_r + damped_r * feedback_;

		float dl = line_l_.ProcessFractional(write_l, delay_samples_l_);
		float dr = line_r_.ProcessFractional(write_r, delay_samples_r_);

		last_read_l_ = dl;
		last_read_r_ = dr;

		// Stereo spread collapses both lines toward a common image.
		if (spread_ < 1.0f) {
			const float mean = 0.5f * (dl + dr);
			dl = mean + (dl - mean) * spread_;
			dr = mean + (dr - mean) * spread_;
		}

		output[i * 2] = in_l * dry + dl * wet;
		output[i * 2 + 1] = in_r * dry + dr * wet;
	}
	return true;
}

void FxDelayEcho::Reset() {
	line_l_.Reset();
	line_r_.Reset();
	lp_l_.Reset();
	lp_r_.Reset();
	hp_l_.Reset();
	hp_r_.Reset();
	last_read_l_ = 0.0f;
	last_read_r_ = 0.0f;
}

std::string FxDelayEcho::GetReport() const {
	return "DelayEcho: L=" + std::to_string(delay_samples_l_ / sample_rate_ * 1000.0f) +
		"ms R=" + std::to_string(delay_samples_r_ / sample_rate_ * 1000.0f) +
		"ms fb=" + std::to_string(feedback_) +
		" mix=" + std::to_string(mix_) +
		(ping_pong_ ? " pingpong" : "");
}

}  // namespace XER::Audio::FX
