#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Mid/side stereo imager in the class of Ozone Imager / Waves S1:
// width control by scaling the side channel relative to mid, plus an
// optional rotation of the stereo field and mono-compatibility-safe
// bass management (low frequencies below a crossover are summed toward
// mono, since wide bass both wastes headroom and disappears on mono
// playback — the standard mastering practice).
class FxStereoWidener {
public:
	FxStereoWidener();
	~FxStereoWidener();

	bool Initialize(float sample_rate);

	void SetWidth(float width);           // 0 mono, 1 unchanged, 2 max wide
	void SetRotationDeg(float degrees);   // rotate the stereo field
	void SetBassMonoHz(float hz);         // below this, force toward mono; 0 off
	void SetMix(float wet);

	// Interleaved stereo in/out.
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float width_ = 1.0f;
	float rotation_rad_ = 0.0f;
	float bass_mono_hz_ = 0.0f;
	float mix_ = 1.0f;
	// Bass crossover state (one-pole low-pass per channel of the side
	// extraction path is unnecessary — filtering the mid sum suffices).
	float bass_lp_l_ = 0.0f;
	float bass_lp_r_ = 0.0f;
	float bass_coeff_ = 0.0f;
};

}  // namespace XER::Audio::FX
