#pragma once

#include <complex>
#include <cstddef>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "audio/dsp_algorithms/dsp_fft_engine.h"

namespace XER::Audio::DSP {

// Uniformly partitioned overlap-save convolution (the standard
// architecture documented in Gardner 1995 and the DSP literature as
// UPOLS): the impulse response is sliced into L-sample partitions, each
// transformed once at load time; the input stream is processed in
// L-sample hops through a frequency-domain delay line. Cost per output
// sample drops from O(ir_length) of the brute-force time-domain engine
// to roughly O(log L · ir_length/L) — a one-second hall IR at 48 kHz
// (48000 taps) is realtime on one core at partition 256, where the
// time-domain ConvolutionEngine is not realtime on any machine.
//
// Latency is one partition (L samples, ~5.3 ms at 256/48k): input must
// accumulate a full hop before its spectrum exists. Zero-latency
// operation in the Gardner sense is the documented extension — the
// first partition in the time domain plus FFT for the tail — and is not
// implemented here yet; for music reverb/cabinet use one-partition
// latency sits well under perception thresholds.
//
// Threading: same contract as the other processors — configure before
// processing, single audio thread inside ProcessBlock.
class PartitionedConvolution {
public:
	using Complex = std::complex<float>;

	PartitionedConvolution();
	~PartitionedConvolution();

	// partition_samples must be a power of two, 64..4096. Larger
	// partitions amortize FFT overhead but add latency.
	bool Initialize(size_t partition_samples, float sample_rate);

	// Load the impulse response. CPU cost is one FFT per partition —
	// done here, never in ProcessBlock.
	bool SetImpulseResponse(const float* ir, size_t ir_size);

	bool ProcessBlock(const float* input, size_t frame_count, float* output);
	void Reset();

	// Latency in samples — one partition — for host compensation.
	size_t GetLatencySamples() const { return partition_; }
	bool IsReady() const { return ready_; }

	std::string GetReport() const;

private:
	bool ProcessHop();

	float sample_rate_ = 48000.0f;
	size_t partition_ = 0;   // L
	size_t fft_size_ = 0;    // N = 2L
	bool ready_ = false;

	// IR partition spectra, p-major: ir_spectra_[p][bin].
	std::vector<std::vector<Complex>> ir_spectra_;
	// Frequency-domain delay line as a ring: fdl_[fdl_pos_] is the
	// newest input-block spectrum.
	std::vector<std::vector<Complex>> fdl_;
	size_t fdl_pos_ = 0;

	// Time-domain bookkeeping.
	std::vector<float> input_history_;   // last N input samples, ring
	size_t input_pos_ = 0;
	size_t hop_fill_ = 0;                // samples accumulated toward next hop
	std::deque<float> output_fifo_;

	// FFTEngine is neither copyable nor movable (unique_ptr backend +
	// user destructor), so the engines are heap-held and sized at
	// Initialize time.
	std::unique_ptr<FFTEngine> fft_forward_;
	std::unique_ptr<FFTEngine> fft_inverse_;
	std::vector<float> time_block_;
	std::vector<Complex> accum_;
	std::vector<float> ifft_out_;
};

}  // namespace XER::Audio::DSP
