#pragma once

#include <cstddef>
#include <string>

namespace XER::Audio::FX {

// FET compressor in the 1176 class: the fastest solid-state gain cell
// ever put in a mainstream compressor — attack times down to tens of
// microseconds, which is why it eats transients nothing else catches —
// fixed-ratio pushbutton matrix (4/8/12/20 plus the famous
// all-buttons-in ratio-crush mode where the cell's feedback goes
// nonlinear), input-drive-as-threshold operation, and a hard class-A
// output stage whose saturation is part of the sound. The color of the
// unit is not a flaw of the modeling here: the hardware's distortion
// at high reduction IS the character engineers reach for on drums and
// aggressive vocals.
class FxDynamicsFet1176 {
public:
	enum class Ratio {
		R4,
		R8,
		R12,
		R20,
		// All-buttons-in: extreme effective ratio with distorted knee,
		// the classic crush.
		ALL_IN
	};

	FxDynamicsFet1176();
	~FxDynamicsFet1176();

	bool Initialize(float sample_rate);

	// Input drive — pushes into the fixed implicit threshold, exactly
	// the hardware's input knob.
	void SetInputDrive(float drive);
	void SetRatio(Ratio ratio);
	// Attack 20 microseconds .. 800 microseconds, hardware clockwise-
	// backwards mapping normalized here to fast..slow.
	void SetAttackMs(float ms);
	void SetReleaseMs(float ms);
	void SetOutputDb(float db);
	// Output stage saturation color, 0..1.
	void SetColor(float amount);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	std::string GetReport() const;

private:
	float RatioValue() const;

	float sample_rate_ = 48000.0f;
	float input_drive_ = 0.5f;
	Ratio ratio_ = Ratio::R4;
	float attack_ms_ = 0.2f;
	float release_ms_ = 100.0f;
	float output_db_ = 0.0f;
	float color_ = 0.3f;

	float env_ = 0.0f;
	float gain_lin_ = 1.0f;
	// Output stage state for the transformer-ish saturation memory.
	float stage_mem_ = 0.0f;
};

}  // namespace XER::Audio::FX
