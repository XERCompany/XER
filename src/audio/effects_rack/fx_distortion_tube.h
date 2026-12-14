#pragma once

#include <cstddef>
#include <string>

#include "../dsp_algorithms/dsp_oversampler.h"

#include "async_io/log_and_debug/io_perf_counter.h"

namespace XER::Audio::FX {

class DistortionTube {
public:
	DistortionTube();
	~DistortionTube();

	void SetDrive(float drive);
	void SetOutputGain(float gain);
	// Enables 4x oversampling of the nonlinear stage — required for
	// clean high drive settings: hard saturation at base rate folds
	// generated harmonics back below Nyquist as inharmonic aliasing.
	// sample_rate is needed for the anti-imaging filter design.
	void Initialize(float sample_rate);
	void SetOversampling(bool enabled);
	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	// Latency of the oversampler in samples — zero when bypassed.
	float GetLatencySamples() const;

	std::string GetReport() const;

private:
	float drive_;
	float output_gain_;
	DSP::Oversampler oversampler_;
	bool oversampling_enabled_ = true;
	bool oversampler_ready_ = false;
	XER::AsyncIO::IO::LogDebug::PerformanceCounter perf_counter_;
};

}  // namespace XER::Audio::FX
