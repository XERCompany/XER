#include "anal_key_detector.h"

#include <algorithm>
#include <cmath>

namespace XER::Audio::AnalysisAI {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// Krumhansl-Schmuckler probe-tone ratings (Krumhansl & Kessler 1982),
// index 0 = tonic pitch class. The values are listeners' mean "fit"
// ratings for each pitch class in a tonal context — the major profile
// peaks on tonic/fifth/third, the minor profile on tonic/minor-third.
constexpr float kProfileMajor[12] = {
	6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f,
	2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f
};
constexpr float kProfileMinor[12] = {
	6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f,
	2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f
};

const char* kNoteNames[12] = {
	"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};

// Pearson correlation between two 12-vectors.
float Correlate(const float* a, const float* b) {
	float ma = 0.0f, mb = 0.0f;
	for (int i = 0; i < 12; ++i) { ma += a[i]; mb += b[i]; }
	ma /= 12.0f; mb /= 12.0f;
	float num = 0.0f, da = 0.0f, db = 0.0f;
	for (int i = 0; i < 12; ++i) {
		const float xa = a[i] - ma;
		const float xb = b[i] - mb;
		num += xa * xb;
		da += xa * xa;
		db += xb * xb;
	}
	const float denom = std::sqrt(da * db);
	return denom > 1.0e-9f ? num / denom : 0.0f;
}
} // namespace

KeyDetector::KeyDetector(int sample_rate)
	: sample_rate_(sample_rate), chroma_(12, 0.0f) {
	fft_ = std::make_unique<DSP::FFTEngine>(4096);
	fft_input_.assign(4096, 0.0f);
}

KeyDetector::~KeyDetector() = default;

bool KeyDetector::ProcessBlock(const float* audio, size_t frame_count) {
	if (audio == nullptr || frame_count == 0) return false;
	// Accumulate into the analysis window; analyze every full window
	// with 50% overlap for temporal stability.
	for (size_t i = 0; i < frame_count; ++i) {
		window_accum_.push_back(audio[i]);
		if (window_accum_.size() >= 4096) {
			std::copy(window_accum_.begin(), window_accum_.begin() + 4096,
			          fft_input_.begin());
			AnalyzeFrame();
			window_accum_.erase(window_accum_.begin(),
			                    window_accum_.begin() + 2048);
		}
	}
	return true;
}

void KeyDetector::AnalyzeFrame() {
	// Hann window — analysis windows must taper or the chroma smears
	// across adjacent pitch classes.
	for (size_t i = 0; i < 4096; ++i) {
		const float w = 0.5f - 0.5f * std::cos(2.0f * kPi * i / 4095.0f);
		fft_input_[i] *= w;
	}
	if (!fft_->Forward(fft_input_.data(), 4096)) return;

	const auto& spectrum = fft_->GetSpectrum();
	const float bin_hz = static_cast<float>(sample_rate_) / 4096.0f;
	// Fold every FFT bin in the musical range (roughly C1..B7) into
	// its pitch class. Weighting by magnitude (not power) matches the
	// perceptual emphasis of the literature implementations.
	for (size_t bin = 1; bin < spectrum.size() / 2; ++bin) {
		const float hz = bin * bin_hz;
		if (hz < 32.0f || hz > 4200.0f) continue;
		const float magnitude = std::abs(spectrum[bin]);
		if (magnitude < 1.0e-6f) continue;
		// Pitch class from frequency: pc = round(12*log2(f/C0)) mod 12.
		const float midi = 69.0f + 12.0f * std::log2(hz / 440.0f);
		const int pc = (static_cast<int>(std::lround(midi)) % 12 + 12) % 12;
		chroma_[pc] += magnitude;
	}
	dirty_ = true;
}

void KeyDetector::ComputeKey() const {
	float best_corr = -2.0f;
	float second_corr = -2.0f;
	int best_pc = -1;
	bool best_minor = false;

	float chroma_arr[12];
	for (int i = 0; i < 12; ++i) chroma_arr[i] = chroma_[i];

	for (int rotation = 0; rotation < 12; ++rotation) {
		// Rotate the chroma so the candidate tonic lands at index 0,
		// matching the probe profile layout.
		float rotated[12];
		for (int i = 0; i < 12; ++i) {
			rotated[i] = chroma_arr[(i + rotation) % 12];
		}
		const float cm = Correlate(rotated, kProfileMajor);
		if (cm > best_corr) {
			second_corr = best_corr;
			best_corr = cm;
			best_pc = rotation;
			best_minor = false;
		} else if (cm > second_corr) {
			second_corr = cm;
		}
		const float cmin = Correlate(rotated, kProfileMinor);
		if (cmin > best_corr) {
			second_corr = best_corr;
			best_corr = cmin;
			best_pc = rotation;
			best_minor = true;
		} else if (cmin > second_corr) {
			second_corr = cmin;
		}
	}

	if (best_pc < 0 || best_corr < 0.3f) {
		cached_key_.clear();
		cached_confidence_ = 0.0f;
		return;
	}
	cached_key_ = std::string(kNoteNames[best_pc]) + (best_minor ? " minor" : " major");
	// Margin over the runner-up, normalized: strong tonal evidence
	// separates the winner clearly.
	cached_confidence_ =
		std::clamp((best_corr - second_corr) * 4.0f, 0.0f, 1.0f);
}

std::string KeyDetector::GetKey() const {
	if (dirty_) {
		ComputeKey();
		dirty_ = false;
	}
	return cached_key_;
}

float KeyDetector::GetConfidence() const {
	if (dirty_) {
		ComputeKey();
		dirty_ = false;
	}
	return cached_confidence_;
}

std::vector<float> KeyDetector::GetChroma() const { return chroma_; }

void KeyDetector::Reset() {
	std::fill(chroma_.begin(), chroma_.end(), 0.0f);
	window_accum_.clear();
	cached_key_.clear();
	cached_confidence_ = 0.0f;
	dirty_ = true;
}

std::string KeyDetector::GetReport() const {
	return "KeyDetector: key=" + GetKey() +
		" conf=" + std::to_string(GetConfidence());
}

} // namespace XER::Audio::AnalysisAI
