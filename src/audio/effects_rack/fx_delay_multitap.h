#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::FX {

// Multi-tap delay with ducking in the class of the studio multitap
// units (TC 2290, Waves H-Delay duck mode, EchoBoy multitap): up to
// four independent taps read from one shared delay line, each with its
// own time/level/pan-flavour output weighting, PLUS a ducking detector
// that listens to the INPUT and turns the taps down while the program
// is playing — echoes bloom in the gaps instead of fighting the
// source, which is the entire reason ducking delays exist on vocals.
class FxDelayMultitap {
public:
	static constexpr size_t kMaxTaps = 4;

	FxDelayMultitap();
	~FxDelayMultitap();

	bool Initialize(float sample_rate);

	// Tap configuration: index 0..3, delay in ms up to 2000, level 0..1.
	// Level 0 disables the tap.
	void SetTap(size_t index, float delay_ms, float level);
	// Feedback around the whole line, 0..0.9.
	void SetFeedback(float feedback);
	// Ducking: how much the input envelope suppresses the taps, 0..1.
	void SetDuckAmount(float amount);
	void SetDuckReleaseMs(float ms);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float tap_ms_[kMaxTaps] = {250.0f, 500.0f, 750.0f, 1000.0f};
	float tap_level_[kMaxTaps] = {0.8f, 0.6f, 0.4f, 0.0f};
	float feedback_ = 0.3f;
	float duck_amount_ = 0.6f;
	float duck_release_ms_ = 300.0f;
	float mix_ = 1.0f;

	// Project delay primitive — one shared line, four fractional reads.
	DSP::CircularDelayLine line_;
	float last_read_tail_ = 0.0f;

	// Ducking detector state.
	float input_env_ = 0.0f;
	float duck_gain_ = 1.0f;
};

}  // namespace XER::Audio::FX
