#pragma once

#include <cstddef>
#include <string>

#include "async_io/log_and_debug/io_perf_counter.h"

namespace XER::Audio::FX {

class DynamicsGate {
public:
	DynamicsGate();
	~DynamicsGate();

	void SetThresholdDb(float threshold_db);
	void SetHoldSamples(size_t hold_samples);
	// Sample rate of the material — the smoothing and envelope
	// constants are time-based, so the rate matters. Default 48k.
	void SetSampleRate(float sample_rate);
	// Reduction depth when closed, 0 silence .. 1 half-level. Real
	// gates rarely close fully — a few dB of remaining floor sounds
	// natural on sustained material.
	void SetRangeDb(float range_db);
	// Hysteresis margin below the open threshold — the gate closes at
	// threshold-hysteresis, preventing chatter on hovering levels.
	void SetHysteresisDb(float hysteresis_db);
	bool ProcessBlock(const float* input, size_t frame_count, float* output);

	std::string GetReport() const;

private:
	float threshold_db_;
	size_t hold_samples_;
	size_t hold_counter_;
	bool gate_open_;
	float gate_gain_;
	float sample_rate_ = 48000.0f;
	float range_db_ = -80.0f;
	float hysteresis_db_ = 4.0f;
	// Envelope follower state for the detector — instantaneous sample
	// level is wrong for gating: a 50 Hz waveform crosses the threshold
	// twice per cycle and the gate would chop every period.
	float env_ = 0.0f;
	XER::AsyncIO::IO::LogDebug::PerformanceCounter perf_counter_;
};

}  // namespace XER::Audio::FX
