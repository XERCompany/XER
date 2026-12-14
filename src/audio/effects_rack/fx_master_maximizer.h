#pragma once

#include <cstddef>
#include <deque>
#include <string>
#include <vector>

namespace XER::Audio::FX {

// Mastering maximizer in the class of the L1/L2-style look-ahead
// limiters: gain into a look-ahead brickwall so loudness comes from
// controlled peak management rather than clipping. The detector
// oversamples 4x — intersample peaks are what distort downstream
// converters and lossy encoders even when sample peaks read clean
// (BS.1770 true-peak motivation applied to limiting, not just
// metering). Release is program-adaptive in the classic maximizer
// sense: fast recovery after isolated transients, slower recovery when
// the program is dense, so sustained loudness does not breathe.
class FxMasterMaximizer {
public:
	FxMasterMaximizer();
	~FxMasterMaximizer();

	bool Initialize(float sample_rate);

	// Input gain before the wall, 0..24 dB.
	void SetInputGainDb(float db);
	// Output ceiling in dBTP — the whole point of the oversampled
	// detector is that this ceiling is a true-peak guarantee.
	void SetCeilingDb(float db);
	// Release base in ms, 50..500.
	void SetReleaseMs(float ms);
	// Look-ahead 1..10 ms. Longer look-ahead — softer attack shaping.
	void SetLookAheadMs(float ms);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float OversampledPeak(float x0, float x1) const;

	float sample_rate_ = 48000.0f;
	float input_gain_db_ = 0.0f;
	float ceiling_db_ = -0.3f;
	float release_ms_ = 150.0f;
	float look_ahead_ms_ = 3.0f;

	// Look-ahead ring, sized in Initialize/SetLookAheadMs.
	std::deque<float> look_ahead_;
	size_t look_ahead_samples_ = 0;

	float gain_lin_ = 1.0f;
	float prev_input_ = 0.0f;
	// Adaptive release statistics.
	float sustained_gr_time_ = 0.0f;
	// Peak-hold state: gain floor held until the causal peak exits the
	// look-ahead ring (moving-minimum behavior over the window).
	float held_gain_ = 1.0f;
	int hold_samples_ = 0;
	float release_scale_ = 1.0f;
	bool oversample_ready_ = false;
};

}  // namespace XER::Audio::FX
