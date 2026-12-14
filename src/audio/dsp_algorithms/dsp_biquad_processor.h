#pragma once

#include <string>

#include "async_io/log_and_debug/io_perf_counter.h"

namespace XER::Audio::DSP {

enum class BiquadType {
	LowPass,
	HighPass,
	BandPass,
	Notch,
	// RBJ cookbook shelf/peak types. These take a gain in decibels —
	// the only types where gain_db means anything.
	LowShelf,
	HighShelf,
	Peaking
};

class BiquadProcessor {
public:
	BiquadProcessor();
	BiquadProcessor(const BiquadProcessor& other);
	BiquadProcessor(BiquadProcessor&& other) noexcept;
	~BiquadProcessor();

	BiquadProcessor& operator=(const BiquadProcessor& other);
	BiquadProcessor& operator=(BiquadProcessor&& other) noexcept;

	bool Configure(BiquadType type, float sample_rate, float frequency, float q);
	// Shelf/peak variant: gain_db is the boost/cut at the shelf edge or
	// the peak center. Reconfigures coefficients atomically.
	bool Configure(BiquadType type, float sample_rate, float frequency, float q,
	               float gain_db);
	float ProcessSample(float sample);
	void Reset();

	std::string GetReport() const;

private:
	BiquadType type_;
	float sample_rate_;
	float frequency_;
	float q_;
	float gain_db_ = 0.0f;
	float b0_;
	float b1_;
	float b2_;
	float a1_;
	float a2_;
	float x1_;
	float x2_;
	float y1_;
	float y2_;
	XER::AsyncIO::IO::LogDebug::PerformanceCounter perf_counter_;

	bool ComputeCoefficients();
};

}  // namespace XER::Audio::DSP
