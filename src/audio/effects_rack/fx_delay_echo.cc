#include "fx_delay_echo.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

FxDelayEcho::FxDelayEcho() = default;
FxDelayEcho::~FxDelayEcho() = default;

bool FxDelayEcho::Initialize(float sample_rate, float max_delay_seconds) {
	if (sample_rate <= 0.0f || max_delay_seconds <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	capacity_ = static_cast<size_t>(sample_rate_ * max_delay_seconds) + 2u;
	left_.buffer.assign(capacity_, 0.0f);
	right_.buffer.assign(capacity_, 0.0f);
	// Sensible echo starting point: a dotted-eighth feel at 375/500 ms.
	SetDelayTimeMs(0, 375.0f);
	SetDelayTimeMs(1, 500.0f);
	UpdateFilterCoeffs();
	return true;
}

void FxDelayEcho::SetDelayTimeMs(int channel, float time_ms) {
	ChannelState& ch = (channel == 0) ? left_ : right_;
	const float max_samples = static_cast<float>(capacity_ > 2 ? capacity_ - 2 : 1);
	ch.delay_samples = std::clamp(time_ms * 0.001f * sample_rate_, 1.0f, max_samples);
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
	// One-pole coefficients, exact at any sample rate.
	lp_coeff_ = 1.0f - std::exp(-2.0f * kPi * lp_hz_ / sample_rate_);
	hp_coeff_ = std::exp(-2.0f * kPi * hp_hz_ / sample_rate_);
}

// Cubic interpolation of the delay line — linear interpolation audibly
// low-passes modulating delays, and echo feedback amplifies the error
// every repeat. Hermite 4-point interpolation is the standard cheap fix.
float FxDelayEcho::ReadInterpolated(const ChannelState& ch, float delay_samples) const {
	if (capacity_ == 0) {
		return 0.0f;
	}
	float read_pos = static_cast<float>(ch.write_pos) - delay_samples;
	while (read_pos < 0.0f) {
		read_pos += static_cast<float>(capacity_);
	}
	const int i1 = static_cast<int>(read_pos) % static_cast<int>(capacity_);
	const int i0 = (i1 + static_cast<int>(capacity_) - 1) % static_cast<int>(capacity_);
	const int i2 = (i1 + 1) % static_cast<int>(capacity_);
	const int i3 = (i1 + 2) % static_cast<int>(capacity_);
	const float frac = read_pos - std::floor(read_pos);

	const float y0 = ch.buffer[static_cast<size_t>(i0)];
	const float y1 = ch.buffer[static_cast<size_t>(i1)];
	const float y2 = ch.buffer[static_cast<size_t>(i2)];
	const float y3 = ch.buffer[static_cast<size_t>(i3)];

	const float c0 = y1;
	const float c1 = 0.5f * (y2 - y0);
	const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
	const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
	return ((c3 * frac + c2) * frac + c1) * frac + c0;
}

bool FxDelayEcho::ProcessBlock(const float* input, size_t frame_count, float* output) {
	if (input == nullptr || output == nullptr || capacity_ == 0) {
		return false;
	}
	const float dry = 1.0f - mix_;
	const float wet = mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float in_l = input[i * 2];
		const float in_r = input[i * 2 + 1];

		float dl = ReadInterpolated(left_, left_.delay_samples);
		float dr = ReadInterpolated(right_, right_.delay_samples);

		// Stereo spread collapses both lines toward a common delay time.
		if (spread_ < 1.0f) {
			const float mean = 0.5f * (dl + dr);
			dl = mean + (dl - mean) * spread_;
			dr = mean + (dr - mean) * spread_;
		}

		output[i * 2] = in_l * dry + dl * wet;
		output[i * 2 + 1] = in_r * dry + dr * wet;

		// Feedback paths: ping-pong cross-injects, otherwise each line
		// feeds itself. The loop signal passes the damping pair before
		// being written back.
		float fb_l = ping_pong_ ? dr : dl;
		float fb_r = ping_pong_ ? dl : dr;

		ChannelState* pair[2] = {&left_, &right_};
		float fb_vals[2] = {fb_l, fb_r};
		float ins[2] = {in_l, in_r};
		for (int c = 0; c < 2; ++c) {
			ChannelState& ch = *pair[c];
			float loop = ins[c] + fb_vals[c] * feedback_;

			// Low-pass damping: one-pole into the loop.
			ch.lp_state += lp_coeff_ * (loop - ch.lp_state);
			// High-pass damping: standard RC differentiator form.
			float hp_out = hp_coeff_ * (ch.hp_state + ch.lp_state - ch.hp_input);
			ch.hp_state = hp_out;
			ch.hp_input = ch.lp_state;

			ch.buffer[ch.write_pos] = hp_out;
			ch.write_pos = (ch.write_pos + 1) % capacity_;
		}
	}
	return true;
}

void FxDelayEcho::Reset() {
	std::fill(left_.buffer.begin(), left_.buffer.end(), 0.0f);
	std::fill(right_.buffer.begin(), right_.buffer.end(), 0.0f);
	left_.write_pos = right_.write_pos = 0;
	left_.lp_state = right_.lp_state = 0.0f;
	left_.hp_state = right_.hp_state = 0.0f;
	left_.hp_input = right_.hp_input = 0.0f;
}

std::string FxDelayEcho::GetReport() const {
	return "DelayEcho: L=" + std::to_string(left_.delay_samples / sample_rate_ * 1000.0f) +
		"ms R=" + std::to_string(right_.delay_samples / sample_rate_ * 1000.0f) +
		"ms fb=" + std::to_string(feedback_) +
		" mix=" + std::to_string(mix_) +
		(ping_pong_ ? " pingpong" : "");
}

}  // namespace XER::Audio::FX
