#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// Tremolo / auto-pan in the class of the standard modulation units
// (Soundtoys Tremolator, Ableton Auto Pan): an LFO amplitude-modulates
// the signal; in stereo mode the two channels run anti-phase for
// auto-panning. LFO shapes cover the musical classics — sine, triangle,
// square (with soft edges), and ramp — plus adjustable symmetry so the
// wave can lean forward or backward like the hardware units.
class FxModTremolo {
public:
	enum class Shape {
		SINE,
		TRIANGLE,
		SQUARE,
		RAMP
	};

	FxModTremolo();
	~FxModTremolo();

	bool Initialize(float sample_rate);

	void SetRateHz(float rate_hz);
	void SetDepth(float depth);       // 0 bypass .. 1 full modulation
	void SetShape(Shape shape);
	void SetSymmetry(float symmetry); // -1 .. 1 waveform skew
	void SetStereoSpreadDeg(float degrees); // L/R LFO phase offset; 180 = autopan
	void SetMix(float wet);

	// channels: 1 mono or 2 interleaved stereo.
	bool ProcessBlock(const float* input, size_t frame_count, float* output, int channels = 2);
	void Reset();

	std::string GetReport() const;

private:
	float LfoValue(float phase) const;

	float sample_rate_ = 48000.0f;
	float rate_hz_ = 5.0f;
	float depth_ = 0.5f;
	Shape shape_ = Shape::SINE;
	float symmetry_ = 0.0f;
	float spread_rad_ = 0.0f;
	float mix_ = 1.0f;
	double phase_ = 0.0;
};

}  // namespace XER::Audio::FX
