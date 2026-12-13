#pragma once

#include <cstddef>
#include <string>

#include "async_io/sync_primitives/mutex_wrapper.h"

namespace XER::Audio::FX {

class DynamicsCompressor {
public:
	DynamicsCompressor();
	~DynamicsCompressor();

	void SetSampleRate(float sample_rate);
	void SetThresholdDb(float threshold_db);
	void SetRatio(float ratio);
	void SetAttackMs(float attack_ms);
	void SetReleaseMs(float release_ms);
	// Soft-knee width in dB, centered on the threshold: inside the knee
	// the compression ratio interpolates quadratically from 1:1 to the
	// full ratio (the classic digital-compressor formulation), avoiding
	// the audible snap of a hard knee on program material. 0 = hard knee.
	void SetKneeWidthDb(float knee_db);
	// Static output trim in dB applied after compression — the usual
	// "makeup gain" stage. Done here rather than by the caller so the
	// gain-reduction metering stays consistent.
	void SetMakeupGainDb(float gain_db);
	bool ProcessBlock(const float* input, size_t frame_count, float* output);

	std::string GetReport() const;

private:
	XER::AsyncIO::IO::Sync::MutexWrapper mutex_;
	float sample_rate_;
	float threshold_db_;
	float ratio_;
	float attack_ms_;
	float release_ms_;
	float envelope_;
	float gain_db_;
	float knee_db_;
	float makeup_db_;
};

}  // namespace XER::Audio::FX
