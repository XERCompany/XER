#include "fx_spectral_freeze.h"

#include "../dsp_algorithms/dsp_denormal_guard.h"

#include <algorithm>
#include <memory>
#include <cmath>

namespace XER::Audio::FX {

FxSpectralFreeze::FxSpectralFreeze() = default;
FxSpectralFreeze::~FxSpectralFreeze() = default;

bool FxSpectralFreeze::Initialize(float sample_rate, size_t fft_size) {
	if (sample_rate <= 0.0f) return false;
	sample_rate_ = sample_rate;
	stft_ = std::make_unique<DSP::STFTProcessor>(fft_size, fft_size / 4);
	const size_t bins = stft_->GetPositiveBinCount();
	frozen_.assign(bins, {0.0f, 0.0f});
	smear_mag_.assign(bins, 0.0f);
	const float hop = static_cast<float>(fft_size / 4);
	// Time constant conversion: smear acts per-frame, frames are hop apart.
	SetSmearTime(smear_seconds_);
	in_stage_.assign(fft_size / 4, 0.0f);
	out_stage_.assign(fft_size * 2, 0.0f);
	in_fill_ = 0;
	out_read_ = 0;
	return true;
}

void FxSpectralFreeze::SetMode(Mode mode) {
	mode_ = mode;
}
void FxSpectralFreeze::SetSmearTime(float seconds) {
	smear_seconds_ = std::clamp(seconds, 0.05f, 5.0f);
	const float frames_per_second = sample_rate_ / static_cast<float>(stft_->GetHopSize());
	smear_coeff_ = std::exp(-1.0f / (smear_seconds_ * frames_per_second));
}
void FxSpectralFreeze::SetMix(float wet) {
	mix_ = std::clamp(wet, 0.0f, 1.0f);
}
void FxSpectralFreeze::CaptureFreeze() {
	freeze_valid_ = false;  // re-captured at the next processed frame
}

bool FxSpectralFreeze::ProcessBlock(const float* input, size_t frame_count, float* output) {
	const DSP::DenormalGuard denormal_guard_;
	if (input == nullptr || output == nullptr) return false;
	const size_t hop = stft_->GetHopSize();
	const float dry = 1.0f - mix_;

	for (size_t i = 0; i < frame_count; ++i) {
		// Stage input into hop-sized chunks.
		in_stage_[in_fill_++] = input[i];
		if (in_fill_ == hop) {
			in_fill_ = 0;
			stft_->Analyze(in_stage_.data(), hop);

			if (mode_ != Mode::BYPASS) {
				auto& spec = stft_->MutableSpectrum();
				const size_t bins = stft_->GetPositiveBinCount();
				switch (mode_) {
				case Mode::FREEZE: {
					if (!freeze_valid_) {
						for (size_t k = 0; k < bins; ++k) frozen_[k] = spec[k];
						freeze_valid_ = true;
					}
					for (size_t k = 0; k < bins; ++k) spec[k] = frozen_[k];
					break;
				}
				case Mode::SMEAR: {
					for (size_t k = 0; k < bins; ++k) {
						const float m = std::abs(spec[k]);
						smear_mag_[k] = smear_valid_
							? smear_coeff_ * smear_mag_[k] + (1.0f - smear_coeff_) * m
							: m;
						// Keep the current phase, impose the time-
						// averaged magnitude — attacks dissolve.
						const float cur = std::max(m, 1e-12f);
						spec[k] *= smear_mag_[k] / cur;
					}
					smear_valid_ = true;
					break;
				}
				case Mode::ROBOTIZE: {
					// Zero the phases: every partial locks to the frame
					// rate — the glottal randomness disappears and the
					// voice reads as machine monotone.
					for (size_t k = 0; k < bins; ++k) {
						spec[k] = {std::abs(spec[k]), 0.0f};
					}
					break;
				}
				case Mode::WHISPERIZE: {
					// Random phases with intact magnitudes: the glottal
					// periodicity is destroyed, formants survive —
					// voiced speech becomes whispered speech.
					for (size_t k = 0; k < bins; ++k) {
						rng_ = rng_ * 1664525u + 1013904223u;
						const float phase = static_cast<float>(rng_ >> 8) *
							(2.0f * 3.14159265f / 16777216.0f);
						const float m = std::abs(spec[k]);
						spec[k] = {m * std::cos(phase), m * std::sin(phase)};
					}
					break;
				}
				default:
					break;
				}
				stft_->RebuildHermitianSpectrum();
			}

			std::vector<float> synth(hop, 0.0f);
			stft_->Synthesize(synth.data(), hop);
			// The output ring is count-tracked: production and
			// consumption rates are equal (one hop in, one hop out), so
			// after priming it is a fixed-latency pipeline.
			for (size_t s = 0; s < hop; ++s) {
				out_stage_[out_write_] = synth[s];
				out_write_ = (out_write_ + 1) % out_stage_.size();
				out_count_ = std::min(out_count_ + 1, out_stage_.size());
			}
		}

		// Pop one sample per input sample — only when the pipeline
		// has data; before priming, output is the dry path.
		float wet = 0.0f;
		if (out_count_ > 0) {
			wet = out_stage_[out_read_];
			out_read_ = (out_read_ + 1) % out_stage_.size();
			--out_count_;
		}
		output[i] = input[i] * dry + wet * mix_;
	}
	return true;
}

void FxSpectralFreeze::Reset() {
	stft_->Reset();
	freeze_valid_ = false;
	smear_valid_ = false;
	in_fill_ = 0;
	out_read_ = 0;
	out_write_ = 0;
	out_count_ = 0;
	std::fill(in_stage_.begin(), in_stage_.end(), 0.0f);
	std::fill(out_stage_.begin(), out_stage_.end(), 0.0f);
}

std::string FxSpectralFreeze::GetReport() const {
	const char* names[] = {"bypass", "freeze", "smear", "robotize", "whisperize"};
	return std::string("SpectralFX: mode=") + names[static_cast<int>(mode_)];
}

} // namespace XER::Audio::FX
