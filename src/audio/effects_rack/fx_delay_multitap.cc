#include "fx_delay_multitap.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

namespace {
float CoeffForMs(float ms, float sample_rate) {
	return std::exp(-1.0f / (ms * 0.001f * sample_rate));
}
}

FxDelayMultitap::FxDelayMultitap() = default;
FxDelayMultitap::~FxDelayMultitap() = default;

bool FxDelayMultitap::Initialize(float sample_rate) {
	if (sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	// 2.2 s capacity — covers the longest tap plus modulation-free
	// feedback build-up headroom.
	return line_.Initialize(static_cast<size_t>(sample_rate * 2.2f));
}

void FxDelayMultitap::SetTap(size_t index, float delay_ms, float level) {
	if (index >= kMaxTaps) {
		return;
	}
	tap_ms_[index] = std::clamp(delay_ms, 1.0f, 2000.0f);
	tap_level_[index] = std::clamp(level, 0.0f, 1.0f);
}
void FxDelayMultitap::SetFeedback(float feedback) {
	feedback_ = std::clamp(feedback, 0.0f, 0.9f);
}
void FxDelayMultitap::SetDuckAmount(float amount) {
	duck_amount_ = std::clamp(amount, 0.0f, 1.0f);
}
void FxDelayMultitap::SetDuckReleaseMs(float ms) {
	duck_release_ms_ = std::clamp(ms, 20.0f, 2000.0f);
}
void FxDelayMultitap::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxDelayMultitap::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const float env_atk = CoeffForMs(5.0f, sample_rate_);
	const float env_rel = CoeffForMs(50.0f, sample_rate_);
	const float duck_rel = CoeffForMs(duck_release_ms_, sample_rate_);
	const float dry = 1.0f - mix_;

	// Longest active tap determines the feedback read point — feedback
	// around the tail tap is the 2290 behaviour.
	float max_ms = 1.0f;
	for (size_t t = 0; t < kMaxTaps; ++t) {
		if (tap_level_[t] > 0.0f) {
			max_ms = std::max(max_ms, tap_ms_[t]);
		}
	}
	const float fb_delay = max_ms * 0.001f * sample_rate_;

	for (size_t i = 0; i < frame_count; ++i) {
		const float x = input[i];

		// Ducking detector on the input.
		const float mag = std::fabs(x);
		const float ec = (mag > input_env_) ? env_atk : env_rel;
		input_env_ = mag + (input_env_ - mag) * ec;
		// Target duck gain: loud input pushes the taps down by
		// duck_amount; quiet passages let the taps bloom back.
		const float duck_target = 1.0f - std::clamp(input_env_ * 4.0f, 0.0f, 1.0f) * duck_amount_;
		if (duck_target < duck_gain_) {
			duck_gain_ = duck_target;  // instant attack on ducking
		} else {
			duck_gain_ = duck_target + (duck_gain_ - duck_target) * duck_rel;
		}

		// Read all taps BEFORE writing — the split API exists precisely
		// for this read-your-own-feedback structure.
		float wet = 0.0f;
		for (size_t t = 0; t < kMaxTaps; ++t) {
			if (tap_level_[t] <= 0.0f) {
				continue;
			}
			const float d = tap_ms_[t] * 0.001f * sample_rate_;
			wet += line_.ReadFractional(d) * tap_level_[t];
		}
		const float tail = line_.ReadFractional(fb_delay);

		line_.Write(x + tail * feedback_);

		output[i] = x * dry + wet * duck_gain_ * mix_;
		last_read_tail_ = tail;
	}
	return true;
}

void FxDelayMultitap::Reset() {
	line_.Reset();
	last_read_tail_ = 0.0f;
	input_env_ = 0.0f;
	duck_gain_ = 1.0f;
}

std::string FxDelayMultitap::GetReport() const {
	return "Multitap: fb=" + std::to_string(feedback_) +
	       " duck=" + std::to_string(duck_amount_);
}

}  // namespace XER::Audio::FX
