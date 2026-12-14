#include "dsp_phase_vocoder.h"

#include <complex>

#include <cmath>
#include <cstring>
#include <algorithm>

namespace XER::Audio::DSP {

namespace {
constexpr float kPi = 3.14159265358979323846f;

inline float WrapPi(float p) {
	while (p > kPi) p -= 2.0f * kPi;
	while (p < -kPi) p += 2.0f * kPi;
	return p;
}
}

PhaseVocoder::PhaseVocoder() = default;
PhaseVocoder::~PhaseVocoder() = default;

bool PhaseVocoder::Initialize(float sample_rate, int fft_size) {
	if (sample_rate <= 0.0f || fft_size < 256 || (fft_size & (fft_size - 1)) != 0) return false;
	sample_rate_ = sample_rate;
	n_ = fft_size;
	fft_ = std::make_unique<FFTEngine>(fft_size);
	window_.assign(n_, 0.0f);
	for (int i = 0; i < n_; ++i) {
		window_[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * i / n_);
	}
	frame_.assign(n_ * 2, 0.0f);
	ana_phase_.assign(n_ / 2 + 1, 0.0f);
	syn_phase_.assign(n_ / 2 + 1, 0.0f);
	mag_prev_.assign(n_ / 2 + 1, 0.0f);
	return true;
}

size_t PhaseVocoder::OutputLengthFor(size_t input_count, float factor) const {
	return static_cast<size_t>(input_count * factor) + n_;
}

bool PhaseVocoder::Process(const float* input, size_t count, float factor, float* output) {
	if (!fft_ || input == nullptr || output == nullptr || factor <= 0.1f || count < static_cast<size_t>(n_)) {
		return false;
	}
	const int half = n_ / 2;
	const int hs = n_ / 4;
	const int ha = std::max(1, static_cast<int>(hs / factor));
	const size_t out_len = OutputLengthFor(count, factor);
	std::memset(output, 0, out_len * sizeof(float));

	// Window-sum normalization: the overlap of squared Hann windows at
	// hop n/4 sums to a constant — exact COLA reconstruction at unity.
	std::vector<float> norm(out_len, 0.0f);

	std::vector<float> prev_ana(half + 1, 0.0f);
	std::fill(syn_phase_.begin(), syn_phase_.end(), 0.0f);
	bool first = true;

	size_t ana_pos = 0;
	size_t syn_pos = 0;
	while (ana_pos + n_ <= count) {
		// Windowed forward FFT of the analysis frame.
		for (int i = 0; i < n_; ++i) {
			frame_[i] = input[ana_pos + i] * window_[i];
		}
		fft_->Forward(frame_.data(), n_);
		const auto& spec = fft_->MutableSpectrum();

		// Magnitudes and analysis phases, positive frequencies.
		std::vector<float> mag(half + 1), phase(half + 1);
		for (int k = 0; k <= half; ++k) {
			const float re = spec[k].real();
			const float im = spec[k].imag();
			mag[k] = std::sqrt(re * re + im * im);
			phase[k] = std::atan2(im, re);
		}

		if (first) {
			for (int k = 0; k <= half; ++k) syn_phase_[k] = phase[k];
			first = false;
		} else {
			// 1. Standard phase propagation per bin: the true frequency
			//    deviation from bin center, advanced by the synthesis hop.
			std::vector<float> prop(half + 1);
			for (int k = 0; k <= half; ++k) {
				const float omega = 2.0f * kPi * k / n_;
				const float expected = omega * ha;
				float dev = WrapPi(phase[k] - prev_ana[k] - expected);
				const float true_freq = omega + dev / ha;
				prop[k] = syn_phase_[k] + true_freq * hs;
			}

			// 2. Identity phase locking: propagate only spectral peaks
			//    freely; force the bins in each peak's region of
			//    influence to keep the ANALYSIS phase relationship to
			//    their peak. A partial's bins then rotate together, the
			//    waveform shape survives the stretch.
			std::vector<float> locked = prop;
			for (int k = 1; k < half; ++k) {
				const bool is_peak = mag[k] > mag[k - 1] && mag[k] >= mag[k + 1] &&
					mag[k] > 1e-6f;
				if (!is_peak) continue;
				// Region of influence: halfway to the neighboring peaks,
				// approximated by the ±2 bin neighborhood (the dominant
				// spectral leakage span of the Hann mainlobe).
				for (int b = std::max(0, k - 2); b <= std::min(half, k + 2); ++b) {
					if (b == k) continue;
					locked[b] = prop[k] + WrapPi(phase[b] - phase[k]);
				}
			}
			syn_phase_ = locked;
		}
		prev_ana = phase;

		// Resynthesis: Hermitian spectrum from positive frequencies.
		auto& syn_spec = fft_->MutableSpectrum();
		for (int k = 0; k <= half; ++k) {
			syn_spec[k] = std::complex<float>(
				mag[k] * std::cos(syn_phase_[k]),
				mag[k] * std::sin(syn_phase_[k]));
			if (k > 0 && k < half) {
				syn_spec[n_ - k] = std::conj(syn_spec[k]);
			}
		}
		fft_->Inverse(frame_.data(), n_);

		// Overlap-add with synthesis window.
		for (int i = 0; i < n_; ++i) {
			if (syn_pos + i < out_len) {
				output[syn_pos + i] += frame_[i] * window_[i];
				norm[syn_pos + i] += window_[i] * window_[i];
			}
		}

		ana_pos += ha;
		syn_pos += hs;
	}

	// COLA normalization.
	for (size_t i = 0; i < out_len; ++i) {
		if (norm[i] > 1e-6f) output[i] /= norm[i];
	}
	return true;
}

} // namespace XER::Audio::DSP
