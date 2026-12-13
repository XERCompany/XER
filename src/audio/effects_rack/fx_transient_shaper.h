#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Transient shaper in the class of SPL Transient Designer / Native
// Instruments Transient Master: independent control over the attack and
// sustain portions of the envelope.
//
// The classical implementation needs no multiband split or FFT: a fast
// envelope follower tracks the instantaneous level, and the gain applied
// to each sample depends on whether the envelope is currently rising
// (attack region) or falling (sustain region). The attack/sustain gains
// are smoothed so the effect never zippers.
class FxTransientShaper {
public:
	FxTransientShaper();
	~FxTransientShaper();

	bool Initialize(float sample_rate);

	void SetAttackGainDb(float gain_db);    // boost/cut of transient peaks
	void SetSustainGainDb(float gain_db);   // boost/cut of decay portions
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float attack_gain_db_ = 0.0f;
	float sustain_gain_db_ = 0.0f;
	float mix_ = 1.0f;
	float envelope_fast_ = 0.0f;
	float envelope_slow_ = 0.0f;
	float gain_smooth_ = 1.0f;
};

}  // namespace XER::Audio::FX
