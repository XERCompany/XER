#pragma once

#include "../dsp_algorithms/dsp_delay_line_circular.h"

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Automatic double tracking (ADT) in the class of the Abbey Road
// technique Ken Townsend built for the Beatles: the dry signal plus a
// vari-speeded copy a few milliseconds apart. Two properties define
// the sound versus a plain chorus or slap delay:
//
//   * The delay time sits in the 8-12 ms region — short enough to fuse
//     into one voice, long enough to decorrelate — and the copy can
//     move BOTH ahead of and behind the original, which is what the
//     two-reel varispeed setup did and a single delayed copy cannot.
//     Here the effect is symmetric around a center delay.
//   * The modulation is slow and irregular-feeling because a hand on
//     an oscillator dial is not an LFO; a triangle-ish drift with two
//     incommensurate rates approximates that human wobble.
//
// RT contract: ProcessBlock allocation-free and lock-free after
// Initialize.
class FxEnhancerAdt {
public:
	FxEnhancerAdt();
	~FxEnhancerAdt();

	bool Initialize(float sample_rate);

	void SetDelayMs(float ms);      // center separation, 4..30 ms
	void SetVarispeed(float amt);   // 0..1 — depth of the pitch wobble
	void SetRate(float hz);         // primary drift rate, 0.05..1 Hz
	void SetSeparation(float sep);  // 0 mono .. 1 wide stereo split
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	bool ProcessBlockStereo(const float* input, size_t frame_count,
	                        float* output_left, float* output_right);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float delay_ms_ = 10.0f;
	float varispeed_ = 0.5f;
	float rate_hz_ = 0.3f;
	float separation_ = 0.5f;
	float mix_ = 0.5f;

	DSP::CircularDelayLine delay_line_;
	double phase_primary_ = 0.0;
	double phase_secondary_ = 0.0;
};

} // namespace XER::Audio::FX
