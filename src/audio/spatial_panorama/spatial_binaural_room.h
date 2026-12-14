#pragma once

// Binaural room simulation — the missing space around the HRTF panner.
//
// An anechoic binaural panner places sources correctly in direction
// but they sound pasted inside the head — what externalizes a source
// (moves it "out there") is the room: early reflections off walls in
// the first 50-80ms carry the distance and size cues, and the diffuse
// late tail carries volume. The implementation is the classic split:
//
//   early: image-source method — the six rectangular walls mirror the
//          source, each image contributes a delayed, attenuated,
//          wall-filtered tap per ear; interaural time differences fall
//          out of the geometry rather than being imposed
//   late:  exponentially decaying noise burst, decorrelated between
//          ears (the standard synthetic BRIR tail), convolved over the
//          output — length and decay scale with room dimensions
//
// This is not a full ray tracer — it is the 6-first-images model that
// game audio has shipped for decades because it nails the perceptual
// essentials at negligible cost.

#include <cstddef>
#include <vector>

namespace XER::Audio::Spatial {

class BinauralRoom {
public:
	BinauralRoom();
	~BinauralRoom();

	bool Initialize(float sample_rate);

	// Room dimensions in meters. Triggers a recompute of reflection
	// taps and tail length.
	void SetDimensions(float width, float depth, float height);
	// Wall absorption 0..1: 0 reflective concrete, 1 dead studio.
	void SetAbsorption(float absorption);

	// Source and listener positions in meters, room origin at the
	// corner; listener faces +depth. Yaw in radians rotates the
	// listener's head (affects ear positions and ITDs).
	void SetSource(float x, float y, float z);
	void SetListener(float x, float y, float z, float yaw);

	// Process one mono input frame into stereo. Per-sample driver
	// matching the panner's style: the caller owns block looping.
	void ProcessSample(float input, float& left, float& right);
	void Reset();

private:
	float sample_rate_ = 48000.0f;

	struct Tap {
		float delay_l = 0.0f;   // samples
		float delay_r = 0.0f;
		float gain_l = 0.0f;
		float gain_r = 0.0f;
	};

	float width_ = 6.0f, depth_ = 8.0f, height_ = 3.0f;
	float absorption_ = 0.3f;
	float sx_ = 3.0f, sy_ = 1.5f, sz_ = 4.0f;
	float lx_ = 3.0f, ly_ = 1.5f, lz_ = 2.0f, yaw_ = 0.0f;

	std::vector<Tap> early_taps_;
	// Late tail: two decorrelated exponentially-decaying noise IRs.
	std::vector<float> tail_l_, tail_r_;

	// Circular delay history for the taps.
	std::vector<float> history_;
	size_t hist_pos_ = 0;
	// Convolution state for the tails.
	std::vector<float> tail_hist_l_, tail_hist_r_;
	size_t tail_pos_l_ = 0, tail_pos_r_ = 0;

	void Recompute();
	void GenerateTails();
	// Speed of sound in air, m/s.
	static constexpr float kSpeedOfSound = 343.0f;
	// Ear half-spacing in meters (~9cm) — sets the ITD scale.
	static constexpr float kEarHalfSpacing = 0.09f;
};

} // namespace XER::Audio::Spatial
