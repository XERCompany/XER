#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "audio/dsp_algorithms/dsp_convolution_partitioned.h"

namespace XER::Audio::FX {

// Convolution reverb on the partitioned overlap-save engine. The
// previous implementation locked a mutex inside ProcessBlock (priority
// inversion on the audio thread), allocated a scratch vector every
// block, and ran a brute-force O(N*M) time-domain convolver that no
// machine keeps realtime for a hall IR. All three are gone: the
// partition engine is realtime for long IRs, scratch is preallocated,
// and the processing path never locks — IR loading/mix changes are
// control-thread operations by contract, as documented on the meter
// and the partition engine.
class ReverbConvolution {
public:
	ReverbConvolution();
	~ReverbConvolution();

	bool Initialize(float sample_rate);
	// Control thread only, before or between processing — the partition
	// table rebuild costs one FFT per partition.
	bool LoadImpulseResponse(const float* ir, size_t ir_size);
	void SetMix(float mix);
	bool ProcessBlock(const float* input, size_t frame_count, float* output);

	// One partition of engine latency — hosts compensate through this.
	size_t GetLatencySamples() const { return convolution_.GetLatencySamples(); }

	std::string GetReport() const;

private:
	float mix_;
	float sample_rate_ = 48000.0f;
	XER::Audio::DSP::PartitionedConvolution convolution_;
	std::vector<float> wet_scratch_;
};

}  // namespace XER::Audio::FX
