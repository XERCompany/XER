#pragma once

#include <cstddef>
#include <string>

#include "audio/dsp_algorithms/dsp_biquad_processor.h"

namespace XER::Audio::FX {

// Stereo bus compressor in the class of the SSL-style "glue" units
// (SSL G-series bus comp, Waves SSL G-Master, and the stock glue
// compressors in every DAW): stereo-linked gain reduction so the stereo
// image never wanders, a fixed ratio/attack matrix, auto release that
// adapts to program material, an optional high-passed sidechain so a
// loud kick does not pump the whole mix, and a mix knob for parallel
// compression straight on the bus. Detection is RMS-flavoured — a
// slightly averaged envelope reads music the way the console units do,
// unlike the instantaneous peak detection of the utility compressor.
class FxDynamicsGlueComp {
public:
	enum class Attack {
		FAST_3MS,
		NORMAL_10MS,
		SLOW_30MS
	};

	FxDynamicsGlueComp();
	~FxDynamicsGlueComp();

	bool Initialize(float sample_rate);

	void SetThresholdDb(float db);
	void SetRatio(float ratio);
	void SetAttack(Attack attack);
	void SetReleaseMs(float ms);
	// Auto release: adapts the recovery within a 100ms..1.2s window to
	// how fast peaks arrive, console-style.
	void SetAutoRelease(bool enabled);
	void SetKneeDb(float db);
	void SetMakeupDb(float db);
	// Sidechain high-pass 20..500 Hz; 120 Hz keeps kick transients out
	// of the detector, the classic glue setting.
	void SetSidechainHpHz(float hz);
	// Parallel compression: 1 = fully compressed, 0.5 = New York style.
	void SetMix(float wet);

	// Detector topology. The hardware bus compressor this module
	// voices is a FEEDBACK design — the detector listens to the gain-
	// controlled output, which softens the ratio at deep reduction and
	// is a large part of why the circuit glues rather than squashes.
	// Feed-forward remains available for precise, predictable control.
	enum class Topology {
		FEEDBACK,   // detector reads post-gain output (console behavior)
		FEEDFORWARD // detector reads the dry input
	};
	void SetTopology(Topology topology);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float SampleToMs(Attack a) const;

	float sample_rate_ = 48000.0f;
	float threshold_db_ = -12.0f;
	float ratio_ = 4.0f;
	Attack attack_ = Attack::NORMAL_10MS;
	float release_ms_ = 200.0f;
	bool auto_release_ = true;
	float knee_db_ = 6.0f;
	float makeup_db_ = 0.0f;
	float sidechain_hp_hz_ = 0.0f;
	float mix_ = 1.0f;
	Topology topology_ = Topology::FEEDBACK;
	float feedback_sample_ = 0.0f;

	// Sidechain filter state (detector only, never in the audio path).
	DSP::BiquadProcessor sc_hp_;
	bool sc_hp_enabled_ = false;

	// Detector envelopes: a fast RMS-ish envelope feeding the attack/
	// release gain smoothing cascade.
	float env_fast_ = 0.0f;
	float env_slow_ = 0.0f;
	float gain_lin_ = 1.0f;
	// Auto-release statistics.
	float last_peak_time_ = 0.0f;
	float time_in_sec_ = 0.0f;
	float auto_release_ms_ = 200.0f;
};

}  // namespace XER::Audio::FX
