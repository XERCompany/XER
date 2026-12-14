#pragma once

#include "../dsp_algorithms/dsp_biquad_processor.h"
#include "../dsp_algorithms/dsp_delay_line_circular.h"

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Headphone crossfeed in the class of the Bauer stereophonic-to-
// binaural DSP (bs2b) and the tone-control-derived HRTF approximation
// literature: loudspeaker listening feeds each ear with BOTH channels
// — the contralateral signal arriving delayed ~300 us and low-passed
// by head shadowing — while headphones feed each ear in isolation,
// which collapses the stereo image inside the head and fatigues.
// Crossfeed reintroduces a controlled amount of the opposite channel
// with frequency-dependent level and interaural delay:
//
//   * low frequencies cross over almost unattenuated — the head is
//     acoustically transparent below ~700 Hz,
//   * high frequencies cross over quietly and with the interaural
//     time delay — head shadowing,
//   * mono compatibility is preserved: center content stays centered.
//
// RT contract: ProcessBlock allocation-free and lock-free after
// Initialize.
class FxEnhancerCrossfeed {
public:
	FxEnhancerCrossfeed();
	~FxEnhancerCrossfeed();

	bool Initialize(float sample_rate);

	// 0 bypass .. 1 full binaural leakage; the bs2b 'middle' preset
	// sits around 0.5-0.65.
	void SetAmount(float amount);
	// Interaural time delay of the contralateral path; 250-400 us is
	// the anatomical range.
	void SetDelayUs(float microseconds);

	bool ProcessBlock(const float* input_left, const float* input_right,
	                  size_t frame_count,
	                  float* output_left, float* output_right);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float amount_ = 0.6f;
	float delay_us_ = 300.0f;

	// Head-shadow crossover split per side.
	DSP::BiquadProcessor lowpass_l_;
	DSP::BiquadProcessor lowpass_r_;
	// Interaural delay on the contralateral path.
	DSP::CircularDelayLine delay_l_;
	DSP::CircularDelayLine delay_r_;
};

} // namespace XER::Audio::FX
