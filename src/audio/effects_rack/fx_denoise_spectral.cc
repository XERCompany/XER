#include "fx_denoise_spectral.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::FX {

FxDenoiseSpectral::FxDenoiseSpectral() = default;
FxDenoiseSpectral::~FxDenoiseSpectral() = default;

bool FxDenoiseSpectral::Initialize(float sample_rate, size_t fft_size, size_t hop_size) {
	if (sample_rate <= 0.0f || fft_size < 64) {
		return false;
	}
	sample_rate_ = sample_rate;
	stft_ = std::make_unique<DSP::STFTProcessor>(fft_size, hop_size);
	noise_floor_.assign(stft_->GetPositiveBinCount(), 0.0f);
	profile_.assign(stft_->GetPositiveBinCount(), 0.0f);
	input_fifo_.clear();
	output_fifo_.clear();
	return true;
}

void FxDenoiseSpectral::SetReductionDb(float db) {
	reduction_db_ = std::clamp(db, 0.0f, 48.0f);
}

void FxDenoiseSpectral::SetFloorDb(float floor_db) {
	floor_db_ = std::clamp(floor_db, -60.0f, -6.0f);
}

void FxDenoiseSpectral::SetLearnMode(bool learning) {
	learning_ = learning;
}

void FxDenoiseSpectral::ClearNoiseProfile() {
	has_profile_ = false;
	std::fill(profile_.begin(), profile_.end(), 0.0f);
}

void FxDenoiseSpectral::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}

bool FxDenoiseSpectral::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) {
		return false;
	}
	const size_t fft_size = stft_->GetFFTSize();
	const float reduction_lin = std::pow(10.0f, reduction_db_ / 20.0f);
	const float floor_lin = std::pow(10.0f, floor_db_ / 20.0f);

	input_fifo_.insert(input_fifo_.end(), input, input + frame_count);
	size_t written = 0;

	while (input_fifo_.size() >= fft_size) {
		if (!stft_->Analyze(input_fifo_.data(), fft_size)) {
			return false;
		}
		input_fifo_.erase(input_fifo_.begin(), input_fifo_.begin() +
			static_cast<std::ptrdiff_t>(stft_->GetHopSize()));

		auto& spectrum = stft_->MutableSpectrum();
		const size_t bins = stft_->GetPositiveBinCount();
		if (noise_floor_.size() != bins) {
			noise_floor_.assign(bins, 0.0f);
			profile_.assign(bins, 0.0f);
		}

		for (size_t bin = 0; bin < bins; ++bin) {
			const float mag = std::abs(spectrum[bin]);

			if (learning_) {
				// Profile mode: the input IS noise — accumulate the floor
				// by slow averaging and skip suppression.
				profile_[bin] = profile_[bin] * 0.95f + mag * 0.05f;
				has_profile_ = true;
				continue;
			}

			// Adaptive floor: rise slowly toward the current magnitude,
			// drop fast below it — noise is what persists in the minima.
			float& floor_v = noise_floor_[bin];
			if (mag < floor_v) {
				floor_v = floor_v * 0.5f + mag * 0.5f;
			} else {
				floor_v = floor_v * 0.995f + mag * 0.005f;
			}

			float effective_floor = floor_v;
			if (has_profile_) {
				effective_floor = std::max(effective_floor, profile_[bin]);
			}

			// Wiener-ish gain: how much of this bin is signal above the
			// noise estimate, scaled by the requested reduction depth.
			const float excess = mag - effective_floor * reduction_lin;
			float gain = 1.0f;
			if (mag > 1e-9f) {
				gain = std::max(excess / mag, floor_lin);
				gain = std::clamp(gain, floor_lin, 1.0f);
			}
			spectrum[bin] *= gain;
		}

		if (learning_) {
			// Pass audio through unmodified while profiling.
			stft_->RebuildHermitianSpectrum();
		}

		std::vector<float> frame_out(fft_size, 0.0f);
		if (!stft_->Synthesize(frame_out.data(), fft_size)) {
			return false;
		}

		// Emit the hop-sized portion into the output fifo.
		output_fifo_.insert(output_fifo_.end(), frame_out.begin(),
			frame_out.begin() + static_cast<std::ptrdiff_t>(stft_->GetHopSize()));
	}

	// Drain whatever is ready; pad the rest with the dry input — the
	// STFT latency means early samples have no processed counterpart.
	for (size_t i = 0; i < frame_count; ++i) {
		float wet_sample = input[i];
		if (!output_fifo_.empty()) {
			wet_sample = output_fifo_.front();
			output_fifo_.erase(output_fifo_.begin());
		}
		output[i] = input[i] * (1.0f - mix_) + wet_sample * mix_;
		(void)written;
	}
	return true;
}

void FxDenoiseSpectral::Reset() {
	stft_->Reset();
	std::fill(noise_floor_.begin(), noise_floor_.end(), 0.0f);
	input_fifo_.clear();
	output_fifo_.clear();
	frames_processed_ = 0;
}

std::string FxDenoiseSpectral::GetReport() const {
	return "Denoise: reduction=" + std::to_string(reduction_db_) +
		"dB floor=" + std::to_string(floor_db_) + "dB" +
		(has_profile_ ? " profiled" : " adaptive");
}

}  // namespace XER::Audio::FX
