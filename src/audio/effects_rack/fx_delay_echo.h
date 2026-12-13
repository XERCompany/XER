#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace XER::Audio::FX {

// Stereo echo/delay in the class of the standard VST echo units
// (EchoBoy, FabFilter Timeless, Waves H-Delay): a pair of feedback delay
// lines with independent times, feedback amount, damping filters inside
// the feedback loop, ping-pong panning and dry/wet mix.
//
// The damping filters matter more than the delay line itself for the
// musical character: every classic echo unit colors the repeats because
// the feedback path is never linear. Here the loop carries a one-pole
// low-pass plus a one-pole high-pass, matching how tape and bucket-
// brigade echoes darken and thin out over repeats.
class FxDelayEcho {
public:
	FxDelayEcho();
	~FxDelayEcho();

	bool Initialize(float sample_rate, float max_delay_seconds = 4.0f);

	void SetDelayTimeMs(int channel, float time_ms);
	void SetFeedback(float feedback);          // 0..~0.99 of the loop gain
	void SetPingPong(bool enabled);            // cross-inject repeats L<->R
	void SetDampingLowpassHz(float hz);        // loop high-frequency loss
	void SetDampingHighpassHz(float hz);       // loop low-frequency loss
	void SetMix(float wet);                    // 0 dry .. 1 wet
	void SetStereoSpread(float spread);        // 0 mono .. 1 full independent

	// input/output are interleaved stereo (2 channels).
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	struct ChannelState {
		std::vector<float> buffer;
		size_t write_pos = 0;
		float lp_state = 0.0f;
		float hp_state = 0.0f;  // previous low-pass output of the HP stage
		float hp_input = 0.0f;  // previous input of the HP stage
		float delay_samples = 0.0f;
	};

	float ReadInterpolated(const ChannelState& ch, float delay_samples) const;
	void UpdateFilterCoeffs();

	float sample_rate_ = 48000.0f;
	size_t capacity_ = 0;
	ChannelState left_;
	ChannelState right_;
	float feedback_ = 0.35f;
	float mix_ = 0.3f;
	float spread_ = 1.0f;
	bool ping_pong_ = false;
	float lp_hz_ = 6000.0f;
	float hp_hz_ = 120.0f;
	float lp_coeff_ = 0.0f;
	float hp_coeff_ = 0.0f;
};

}  // namespace XER::Audio::FX
