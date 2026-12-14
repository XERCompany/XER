#pragma once

// Extended Karplus-Strong plucked string (Jaffe & Smith 1983) —
// physical modeling synthesis.
//
// The original Karplus-Strong algorithm — noise burst into a feedback
// delay line with a two-point averaging lowpass in the loop — is
// already a recognizable string. The Jaffe-Smith extensions fix its
// musical defects:
//
//   - fractional delay: the loop length must be exactly fs/f0 + 0.5
//     samples (the two-point average itself contributes half a sample),
//     so an allpass or linear-interpolation fractional section tunes
//     the string off the semitone grid of integer delays
//   - dynamics control: pluck position emulation by weighting the
//     noise burst — a pick near the bridge excites high harmonics,
//     near the middle suppresses them
//   - decay control: a one-pole loss filter in the loop sets the
//     frequency-dependent damping; stiffness (inharmonicity) is left
//     out deliberately — this model targets plucked strings and
//     mallets where the loop filter dominates the sound
//
// Uses the project CircularDelayLine for the fractional loop.

#include <cstddef>
#include <vector>

#include "../dsp_algorithms/dsp_delay_line_circular.h"

namespace XER::Audio::Synth {

class StringKS {
public:
	StringKS();
	~StringKS();

	bool Initialize(float sample_rate);

	// Strike the string. frequency Hz, velocity 0..1.
	void NoteOn(float frequency, float velocity);
	void NoteOff();

	// brightness 0..1 scales the loop lowpass cutoff (frequency-
	// dependent decay: high harmonics die first, as in real strings).
	void SetBrightness(float brightness);
	// pluck position along the string 0.05..0.5 (0.5 = midpoint,
	// hollow sound; 0.1 = near bridge, bright sound).
	void SetPluckPosition(float position);
	// decay time multiplier: 1.0 natural, >1 sustain pedal feel.
	void SetSustain(float factor);

	bool ProcessBlock(float* output, size_t frame_count);
	void Reset();
	bool IsActive() const { return active_; }

private:
	float sample_rate_ = 48000.0f;
	DSP::CircularDelayLine line_;
	float loop_state_ = 0.0f;    // one-pole loss filter state
	float loop_coeff_ = 0.5f;    // loss filter coefficient
	float velocity_ = 0.0f;
	bool active_ = false;
	float brightness_ = 0.8f;
	float pluck_position_ = 0.2f;
	float sustain_ = 1.0f;
	unsigned rng_ = 22222;
	float delay_samples_ = 100.0f;
	size_t burst_len_ = 0;
	size_t burst_pos_ = 0;
	float burst_coeff_ = 0.5f;
	float burst_state_ = 0.0f;
};

} // namespace XER::Audio::Synth
