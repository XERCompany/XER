#include "dsp_convolution_partitioned.h"

#include <algorithm>
#include <cstring>

namespace XER::Audio::DSP {

namespace {
bool IsPowerOfTwo(size_t v) {
	return v != 0 && (v & (v - 1)) == 0;
}
}

PartitionedConvolution::PartitionedConvolution() = default;
PartitionedConvolution::~PartitionedConvolution() = default;

bool PartitionedConvolution::Initialize(size_t partition_samples, float sample_rate) {
	if (!IsPowerOfTwo(partition_samples) || partition_samples < 64 ||
	    partition_samples > 4096 || sample_rate <= 0.0f) {
		return false;
	}
	sample_rate_ = sample_rate;
	partition_ = partition_samples;
	fft_size_ = partition_samples * 2;
	fft_forward_ = std::make_unique<FFTEngine>(fft_size_);
	fft_inverse_ = std::make_unique<FFTEngine>(fft_size_);
	time_block_.assign(fft_size_, 0.0f);
	accum_.assign(fft_size_, Complex(0.0f, 0.0f));
	ifft_out_.assign(fft_size_, 0.0f);
	input_history_.assign(fft_size_, 0.0f);
	input_pos_ = 0;
	hop_fill_ = 0;
	output_fifo_.clear();
	ir_spectra_.clear();
	fdl_.clear();
	fdl_pos_ = 0;
	ready_ = true;
	return true;
}

bool PartitionedConvolution::SetImpulseResponse(const float* ir, size_t ir_size) {
	if (!ready_ || ir == nullptr || ir_size == 0) {
		return false;
	}
	const size_t num_partitions = (ir_size + partition_ - 1) / partition_;
	ir_spectra_.assign(num_partitions, std::vector<Complex>(fft_size_, Complex(0.0f, 0.0f)));

	std::vector<float> padded(fft_size_, 0.0f);
	for (size_t p = 0; p < num_partitions; ++p) {
		std::fill(padded.begin(), padded.end(), 0.0f);
		const size_t base = p * partition_;
		const size_t count = std::min(partition_, ir_size - base);
		std::memcpy(padded.data(), ir + base, count * sizeof(float));
		if (!fft_forward_->Forward(padded.data(), fft_size_)) {
			return false;
		}
		ir_spectra_[p] = fft_forward_->GetSpectrum();
	}

	// Frequency-domain delay line sized to the partition count.
	fdl_.assign(num_partitions, std::vector<Complex>(fft_size_, Complex(0.0f, 0.0f)));
	fdl_pos_ = 0;
	std::fill(input_history_.begin(), input_history_.end(), 0.0f);
	input_pos_ = 0;
	hop_fill_ = 0;
	output_fifo_.clear();
	return true;
}

bool PartitionedConvolution::ProcessHop() {
	// Assemble the N-sample overlap-save window: the last L samples of
	// the previous window followed by the L newest ones. input_history_
	// is a ring with input_pos_ one past the newest sample.
	for (size_t n = 0; n < fft_size_; ++n) {
		// Read backwards from the newest sample.
		const size_t idx = (input_pos_ + fft_size_ - 1 - n) % fft_size_;
		time_block_[fft_size_ - 1 - n] = input_history_[idx];
	}
	if (!fft_forward_->Forward(time_block_.data(), fft_size_)) {
		return false;
	}

	// Rotate the frequency-domain delay line: position for the newest
	// spectrum moves one step back modulo the partition count, so the
	// oldest slot gets overwritten — no copying.
	if (fdl_pos_ == 0) {
		fdl_pos_ = fdl_.size() - 1;
	} else {
		--fdl_pos_;
	}
	fdl_[fdl_pos_] = fft_forward_->GetSpectrum();

	// Multiply-accumulate across partitions: input spectrum from p hops
	// ago convolves with IR partition p.
	std::fill(accum_.begin(), accum_.end(), Complex(0.0f, 0.0f));
	for (size_t p = 0; p < ir_spectra_.size(); ++p) {
		const size_t slot = (fdl_pos_ + p) % fdl_.size();
		const std::vector<Complex>& x = fdl_[slot];
		const std::vector<Complex>& h = ir_spectra_[p];
		for (size_t k = 0; k < fft_size_; ++k) {
			accum_[k] += x[k] * h[k];
		}
	}

	// Inverse transform: the first L output samples are circular
	// convolution aliasing and are discarded — the valid linear result
	// of overlap-save sits in the second half.
	fft_inverse_->MutableSpectrum() = accum_;
	if (!fft_inverse_->Inverse(ifft_out_.data(), fft_size_)) {
		return false;
	}
	for (size_t n = partition_; n < fft_size_; ++n) {
		output_fifo_.push_back(ifft_out_[n]);
	}
	return true;
}

bool PartitionedConvolution::ProcessBlock(const float* input, size_t frame_count, float* output) {
	if (!ready_ || input == nullptr || output == nullptr || frame_count == 0) {
		return false;
	}
	if (ir_spectra_.empty()) {
		// No IR loaded: pass silence rather than garbage, but report the
		// misuse through the return value.
		std::fill(output, output + frame_count, 0.0f);
		return false;
	}

	for (size_t i = 0; i < frame_count; ++i) {
		input_history_[input_pos_] = input[i];
		input_pos_ = (input_pos_ + 1) % fft_size_;
		++hop_fill_;
		if (hop_fill_ >= partition_) {
			hop_fill_ = 0;
			if (!ProcessHop()) {
				return false;
			}
		}
		if (!output_fifo_.empty()) {
			output[i] = output_fifo_.front();
			output_fifo_.pop_front();
		} else {
			// Warm-up: the first partition of output is the latency
			// period documented in the header.
			output[i] = 0.0f;
		}
	}
	return true;
}

void PartitionedConvolution::Reset() {
	std::fill(input_history_.begin(), input_history_.end(), 0.0f);
	input_pos_ = 0;
	hop_fill_ = 0;
	output_fifo_.clear();
	for (auto& slot : fdl_) {
		std::fill(slot.begin(), slot.end(), Complex(0.0f, 0.0f));
	}
	fdl_pos_ = 0;
}

std::string PartitionedConvolution::GetReport() const {
	return "PartitionedConvolution: L=" + std::to_string(partition_) +
	       " partitions=" + std::to_string(ir_spectra_.size()) +
	       " latency=" + std::to_string(partition_);
}

}  // namespace XER::Audio::DSP
