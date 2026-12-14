#include "anal_onset_detection.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

namespace XER::Audio::AnalysisAI {

OnsetDetector::OnsetDetector(size_t window_size, size_t hop_size)
	: window_size_(window_size),
	  hop_size_(hop_size),
	  mutex_("onset_detector"),
	  stft_processor_(window_size, hop_size) {
	perf_counter_.Enable();
}

OnsetDetector::~OnsetDetector() = default;

bool OnsetDetector::DetectOnsetsFromFile(
	const XER::Audio::Core::AudioSourceLoadOptions& load_options,
	std::string* error_out) {
	XER::Audio::Core::AudioSourceBuffer source_buffer;
	if (!XER::Audio::Core::AudioSourceLoader::Load(load_options, &source_buffer, error_out)) {
		return false;
	}
	return DetectOnsets(source_buffer.samples.data(), source_buffer.samples.size(), source_buffer.sample_rate);
}

bool OnsetDetector::DetectOnsets(const float* audio, size_t frame_count, int sample_rate) {
	if (audio == nullptr || frame_count < window_size_ || sample_rate <= 0) {
		return false;
	}

	XER::AsyncIO::IO::Sync::MutexWrapper::ScopedLock lock(mutex_);
	perf_counter_.StartCounter("onset_detection");

	onset_frames_.clear();
	onset_strengths_.clear();
	flux_curve_.clear();
	stft_processor_.Reset();

	std::vector<float> previous_spectrum(stft_processor_.GetPositiveBinCount(), 0.0f);

	for (size_t offset = 0; offset + window_size_ <= frame_count; offset += hop_size_) {
		if (!stft_processor_.AnalyzeFrame(audio + offset, window_size_)) {
			continue;
		}

		const auto& spectrum = stft_processor_.GetSpectrum();
		// SuperFlux (Boeck & Widmer 2013) upgrades over plain spectral
		// flux, both validated on the standard onset benchmarks:
		//
		//   1. Logarithmic magnitude compression: energy in music is
		//      spread over orders of magnitude, and linear flux is
		//      dominated by the loudest partials — quiet onsets under
		//      loud sustained material vanish. Log compresses the
		//      dynamic range so all partials contribute comparably.
		//   2. Maximum-filtered reference frame: during vibrato or
		//      glissando the energy of a partial slides across adjacent
		//      bins, and bin-wise flux fires on the shift even though
		//      no new note started. Comparing against the per-bin
		//      maximum over a small frequency neighbourhood (+/-1 bin)
		//      cancels those tracking artifacts while real onsets —
		//      broadband energy rises — still register.
		float flux = 0.0f;
		for (size_t index = 0; index < previous_spectrum.size(); ++index) {
			const float magnitude =
				std::log1p(1000.0f * std::abs(spectrum[index]));
			float reference = previous_spectrum[index];
			if (index > 0) {
				reference = std::max(reference, previous_spectrum[index - 1]);
			}
			if (index + 1 < previous_spectrum.size()) {
				reference = std::max(reference, previous_spectrum[index + 1]);
			}
			const float delta = magnitude - reference;
			if (delta > 0.0f) {
				flux += delta;
			}
			previous_spectrum[index] = magnitude;
		}

		flux_curve_.push_back(flux);
		const float threshold = ComputeAdaptiveThreshold(flux_curve_, flux_curve_.size() - 1);
		// Peak picking with local-maximum constraint and a refractory
		// window: an onset is the PEAK of the flux lobe, not every frame
		// that crosses the threshold. Without this, one drum hit
		// registers as a cluster of duplicate onsets on consecutive
		// hops. 50ms refractory matches the fastest musically meaningful
		// onset density (roughly 32nd notes at 150bpm is ~50ms).
		const size_t n_flux = flux_curve_.size();
		const size_t refractory_frames =
			std::max<size_t>(1, static_cast<size_t>(0.05 * sample_rate / hop_size_));
		bool refractory_clear = true;
		if (!onset_frames_.empty()) {
			const size_t last_onset_hop = onset_frames_.back() / hop_size_;
			refractory_clear = (n_flux - 1) - last_onset_hop >= refractory_frames;
		}
		// Local maximum test uses the previous frame once the current
		// flux is known: the previous frame is a peak if it exceeded
		// both its predecessor and the current value.
		if (n_flux >= 2 && refractory_clear) {
			const float prev_flux = flux_curve_[n_flux - 2];
			const float prev_threshold =
				ComputeAdaptiveThreshold(flux_curve_, n_flux - 2);
			if (prev_flux > prev_threshold * 1.5f && prev_flux >= flux) {
				onset_frames_.push_back(offset - hop_size_);
				onset_strengths_.push_back(prev_flux);
			}
		}
	}

	perf_counter_.StopCounter("onset_detection");
	return true;
}

void OnsetDetector::Reset() {
	XER::AsyncIO::IO::Sync::MutexWrapper::ScopedLock lock(mutex_);
	onset_frames_.clear();
	onset_strengths_.clear();
	flux_curve_.clear();
	stft_processor_.Reset();
}

std::vector<double> OnsetDetector::GetOnsetTimesSeconds(int sample_rate) const {
	std::vector<double> times;
	if (sample_rate <= 0) {
		return times;
	}

	times.reserve(onset_frames_.size());
	for (size_t frame : onset_frames_) {
		times.push_back(static_cast<double>(frame) / static_cast<double>(sample_rate));
	}
	return times;
}

float OnsetDetector::GetAverageStrength() const {
	if (onset_strengths_.empty()) {
		return 0.0f;
	}

	return std::accumulate(onset_strengths_.begin(), onset_strengths_.end(), 0.0f) /
		static_cast<float>(onset_strengths_.size());
}

std::string OnsetDetector::GetReport() const {
	return "OnsetDetector: onsets=" + std::to_string(onset_frames_.size()) +
		", avg_flux=" + std::to_string(GetAverageStrength());
}

float OnsetDetector::ComputeAdaptiveThreshold(const std::vector<float>& flux_curve, size_t index) {
	if (flux_curve.empty()) {
		return 0.0f;
	}

	const size_t begin = index > 8 ? index - 8 : 0;
	const auto begin_it = flux_curve.begin() + static_cast<std::ptrdiff_t>(begin);
	const auto end_it = flux_curve.begin() + static_cast<std::ptrdiff_t>(index + 1);
	const float local_mean = std::accumulate(begin_it, end_it, 0.0f) /
		static_cast<float>(index - begin + 1);
	return std::max(local_mean, 1e-6f);
}

}  // namespace XER::Audio::AnalysisAI
