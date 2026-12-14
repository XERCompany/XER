#include "synth_string_ks.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::Synth {

StringKS::StringKS() = default;
StringKS::~StringKS() = default;

bool StringKS::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) return false;
	sample_rate_ = sample_rate;
	// Longest string at 40 Hz plus margin.
	return line_.Initialize(static_cast<size_t>(sample_rate / 35.0f) + 4);
}

void StringKS::NoteOn(float frequency, float velocity) {
	if (frequency < 20.0f || frequency > sample_rate_ * 0.25f) return;
	velocity_ = std::clamp(velocity, 0.0f, 1.0f);

	// Loop length: the two-point averaging filter contributes half a
	// sample of delay, so the line must be exactly fs/f0 - 0.5 long.
	const float loop_samples = sample_rate_ / frequency;
	const float line_delay = std::max(2.0f, loop_samples - 0.5f);
	delay_samples_ = line_delay;

	// Excitation: noise burst the length of one period, weighted by the
	// pluck position — harmonic suppression by nulling the modes whose
	// nodes sit at the pluck point. Approximated by lowpassing the
	// burst more heavily for central plucks (darker excitation).
	burst_len_ = static_cast<size_t>(loop_samples);
	burst_pos_ = 0;
	// Pluck brightness: near-bridge keeps full noise, midpoint strips
	// highs — implemented as a one-pole on the burst itself.
	burst_coeff_ = std::clamp(1.0f - (pluck_position_ - 0.05f) * 2.2f, 0.05f, 0.9f);
	burst_state_ = 0.0f;

	// Loop loss: brightness scales the damping so high harmonics decay
	// faster than the fundamental — the defining spectral envelope of
	// string decay. Sustain multiplies the effective loop gain toward 1.
	loop_coeff_ = 0.5f * (1.0f - brightness_ * 0.6f);
	active_ = true;
}

void StringKS::NoteOff() {
	// Damp quickly rather than cutting — mute the loop gain.
	sustain_ = 0.0f;
}

void StringKS::SetBrightness(float brightness) {
	brightness_ = std::clamp(brightness, 0.0f, 1.0f);
}
void StringKS::SetPluckPosition(float position) {
	pluck_position_ = std::clamp(position, 0.05f, 0.5f);
}
void StringKS::SetSustain(float factor) {
	sustain_ = std::clamp(factor, 0.0f, 4.0f);
}

bool StringKS::ProcessBlock(float* output, size_t frame_count) {
	if (output == nullptr || !active_) return false;

	// Loop gain toward target decay: brightness damps highs, sustain
	// stretches overall decay. The feedback must stay strictly under
	// 1 — energy conservation of the physical string.
	const float loss = 1.0f - 0.06f * (1.0f - brightness_) - 0.02f;
	const float gain = std::min(0.9999f, loss * (0.55f + 0.45f * std::clamp(sustain_, 0.0f, 1.0f))
		+ (sustain_ > 1.0f ? (sustain_ - 1.0f) * 0.11f : 0.0f));

	for (size_t i = 0; i < frame_count; ++i) {
		// Excitation burst while it lasts.
		float excite = 0.0f;
		if (burst_pos_ < burst_len_) {
			rng_ = rng_ * 1664525u + 1013904223u;
			const float noise = (static_cast<float>(rng_ >> 9) * (1.0f / 4194304.0f) - 1.0f);
			burst_state_ += burst_coeff_ * (noise - burst_state_);
			excite = burst_state_ * velocity_;
			++burst_pos_;
		}

		// The KS loop: read the delayed sample, apply the frequency-
		// dependent loss filter (two-point average plus one-pole tilt),
		// feed back with the excitation summed in.
		const float delayed = line_.ReadFractional(delay_samples_);
		const float avg = 0.5f * (delayed + loop_state_);
		loop_state_ = avg + loop_coeff_ * (loop_state_ - avg);
		const float feedback = avg * gain;
		const float into_line = feedback + excite;
		line_.Write(into_line);
		output[i] = delayed;
	}

	// Silence detection: when the burst is long gone and the loop state
	// is tiny, stop producing denormals and CPU.
	if (burst_pos_ >= burst_len_ && std::fabs(loop_state_) < 1e-6f && sustain_ == 0.0f) {
		active_ = false;
	}
	return true;
}

void StringKS::Reset() {
	line_.Reset();
	loop_state_ = 0.0f;
	burst_state_ = 0.0f;
	burst_pos_ = burst_len_ = 0;
	active_ = false;
}

} // namespace XER::Audio::Synth
