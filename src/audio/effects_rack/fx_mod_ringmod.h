#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Ring modulator in the class of the classic diode-ring units (and the
// stock ring-mod plugins in every DAW): multiplication of the input by a
// carrier oscillator. Multiplication by a sine shifts the spectrum to
// sum/difference sidebands — at low carrier rates it is a harsh tremolo,
// at audio rates it produces the inharmonic bell/metal timbres the
// effect is known for. Sine/square carrier shapes cover the smooth and
// the aggressive classics.
class FxModRingmod {
public:
	enum class Carrier {
		SINE,
		SQUARE
	};

	FxModRingmod();
	~FxModRingmod();

	bool Initialize(float sample_rate);

	void SetFrequencyHz(float hz);
	void SetCarrier(Carrier carrier);
	void SetMix(float wet);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float sample_rate_ = 48000.0f;
	float freq_hz_ = 30.0f;
	Carrier carrier_ = Carrier::SINE;
	float mix_ = 1.0f;
	double phase_ = 0.0;
};

}  // namespace XER::Audio::FX
