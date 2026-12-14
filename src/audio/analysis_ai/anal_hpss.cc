#include "anal_hpss.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace XER::Audio::AnalysisAI {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// Median of a small window — kernel sizes here are odd and small
// (17-63), so a copy + nth_element is the right cost/complexity point.
float MedianOf(const float* data, size_t count, float* scratch) {
	std::memcpy(scratch, data, count * sizeof(float));
	std::nth_element(scratch, scratch + count / 2, scratch + count);
	return scratch[count / 2];
}
} // namespace

HpssSeparator::HpssSeparator(int sample_rate) : sample_rate_(sample_rate) {}
HpssSeparator::~HpssSeparator() = default;

bool HpssSeparator::Separate(const float* audio, size_t frame_count,
                             std::vector<float>* harmonic_out,
                             std::vector<float>* percussive_out,
                             size_t time_kernel, size_t freq_kernel) {
	if (audio == nullptr || harmonic_out == nullptr ||
	    percussive_out == nullptr || frame_count < 4096) {
		return false;
	}

	// 2048/512 is the librosa reference geometry: 46ms windows resolve
	// drum transients tightly enough while giving ~21 Hz frequency
	// resolution at 44.1k for the harmonic ridges.
	const size_t win = 2048;
	const size_t hop = 512;
	const size_t bins = win / 2 + 1;
	const size_t n_frames = (frame_count - win) / hop + 1;
	if (n_frames < time_kernel + 2) return false;

	DSP::FFTEngine fft(win);
	std::vector<float> window(win);
	for (size_t i = 0; i < win; ++i) {
		window[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * i / (win - 1));
	}

	// ---- forward STFT, magnitude + phase kept separately ----
	std::vector<std::vector<float>> mags(n_frames, std::vector<float>(bins, 0.0f));
	std::vector<std::vector<DSP::FFTEngine::Complex>> spectra(
		n_frames, std::vector<DSP::FFTEngine::Complex>(bins));

	std::vector<float> frame(win);
	for (size_t f = 0; f < n_frames; ++f) {
		const size_t off = f * hop;
		for (size_t i = 0; i < win; ++i) {
			frame[i] = audio[off + i] * window[i];
		}
		if (!fft.Forward(frame.data(), win)) return false;
		const auto& spec = fft.GetSpectrum();
		for (size_t b = 0; b < bins; ++b) {
			spectra[f][b] = spec[b];
			mags[f][b] = std::abs(spec[b]);
		}
	}

	// ---- median filtering ----
	// Harmonic-enhanced: for each frequency bin, median across time.
	std::vector<std::vector<float>> harm(n_frames, std::vector<float>(bins, 0.0f));
	std::vector<std::vector<float>> perc(n_frames, std::vector<float>(bins, 0.0f));

	const size_t tk = time_kernel | 1;  // force odd
	const size_t fk = freq_kernel | 1;
	std::vector<float> scratch(std::max(tk, fk) + 2);

	for (size_t b = 0; b < bins; ++b) {
		for (size_t f = 0; f < n_frames; ++f) {
			// Window centered on frame f, clamped at the edges — edge
			// truncation is the standard practice here.
			const size_t half = tk / 2;
			const size_t lo = f >= half ? f - half : 0;
			const size_t hi = std::min(f + half, n_frames - 1);
			float vals[80];
			size_t n = 0;
			for (size_t t = lo; t <= hi && n < 80; ++t) vals[n++] = mags[t][b];
			float local[80];
			harm[f][b] = MedianOf(vals, n, local);
		}
	}
	// Percussive-enhanced: for each frame, median across frequency.
	for (size_t f = 0; f < n_frames; ++f) {
		for (size_t b = 0; b < bins; ++b) {
			const size_t half = fk / 2;
			const size_t lo = b >= half ? b - half : 0;
			const size_t hi = std::min(b + half, bins - 1);
			float vals[80];
			size_t n = 0;
			for (size_t t = lo; t <= hi && n < 80; ++t) vals[n++] = mags[f][t];
			float local[80];
			perc[f][b] = MedianOf(vals, n, local);
		}
	}

	// ---- soft masks + inverse STFT with overlap-add ----
	harmonic_out->assign(frame_count, 0.0f);
	percussive_out->assign(frame_count, 0.0f);
	std::vector<float> norm(frame_count, 0.0f);

	std::vector<float> inv_h(win), inv_p(win);
	for (size_t f = 0; f < n_frames; ++f) {
		// Rebuild full-length spectra with masks applied — the engine
		// inverse expects the full spectrum layout it produced.
		DSP::FFTEngine inv_fft(win);
		auto& spec_h = inv_fft.MutableSpectrum();
		spec_h.assign(win, {0.0f, 0.0f});
		for (size_t b = 0; b < bins; ++b) {
			const float h2 = harm[f][b] * harm[f][b];
			const float p2 = perc[f][b] * perc[f][b];
			const float total = h2 + p2;
			const float hm = total > 1.0e-12f ? h2 / total : 0.5f;
			spec_h[b] = spectra[f][b] * hm;
			// Hermitian mirror: the inverse FFT expects the full
			// conjugate-symmetric spectrum, not just the positive half.
			if (b > 0 && b < win / 2) {
				spec_h[win - b] = std::conj(spectra[f][b] * hm);
			}
		}
		if (!inv_fft.Inverse(inv_h.data(), win)) return false;

		DSP::FFTEngine inv_fft2(win);
		auto& spec_p = inv_fft2.MutableSpectrum();
		spec_p.assign(win, {0.0f, 0.0f});
		for (size_t b = 0; b < bins; ++b) {
			const float h2 = harm[f][b] * harm[f][b];
			const float p2 = perc[f][b] * perc[f][b];
			const float total = h2 + p2;
			const float pm = total > 1.0e-12f ? p2 / total : 0.5f;
			spec_p[b] = spectra[f][b] * pm;
			if (b > 0 && b < win / 2) {
				spec_p[win - b] = std::conj(spectra[f][b] * pm);
			}
		}
		if (!inv_fft2.Inverse(inv_p.data(), win)) return false;

		const size_t off = f * hop;
		for (size_t i = 0; i < win; ++i) {
			// Re-synthesis windowing: applying the window again and
			// normalizing by the summed squared window is the correct
			// COLA reconstruction for analysis-modify-synthesis.
			const float w = window[i];
			(*harmonic_out)[off + i] += inv_h[i] * w;
			(*percussive_out)[off + i] += inv_p[i] * w;
			norm[off + i] += w * w;
		}
	}

	for (size_t i = 0; i < frame_count; ++i) {
		if (norm[i] > 1.0e-6f) {
			(*harmonic_out)[i] /= norm[i];
			(*percussive_out)[i] /= norm[i];
		}
	}

	frames_analyzed_ = n_frames;
	return true;
}

std::string HpssSeparator::GetReport() const {
	return "HPSS: frames=" + std::to_string(frames_analyzed_);
}

} // namespace XER::Audio::AnalysisAI
