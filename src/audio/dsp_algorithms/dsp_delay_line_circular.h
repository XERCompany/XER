
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace XER::Audio::DSP {

class CircularDelayLine {
public:
	CircularDelayLine();
	~CircularDelayLine();

	bool Initialize(size_t max_delay_samples);
	void SetDelaySamples(size_t delay_samples);
	void Reset();

	float Process(float sample);
	// Fractional-delay read with cubic Hermite interpolation — eliminates
	// the zipper/aliasing artifacts of integer-sample modulation delays.
	float ProcessFractional(float sample, float delay_samples);

	// Split read/write access for structures whose write value depends on
	// the read result of the same sample — allpass cells, feedback loops
	// with frequency-dependent damping, waveguide elements. The coupled
	// Process() cannot express those (write and read are one call), so
	// feedback around the element silently acquires an extra sample of
	// delay. Read never advances state; Write stores and advances.
	float ReadFractional(float delay_samples) const;
	void Write(float sample);

	size_t GetMaxDelaySamples() const { return max_delay_samples_; }
	std::string GetReport() const;

private:
	size_t max_delay_samples_;
	size_t delay_samples_;
	size_t write_index_;
	std::vector<float> buffer_;
};

}  // namespace XER::Audio::DSP
