#pragma once

#include "../dsp_algorithms/dsp_fft_engine.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace XER::Audio::AnalysisAI {

// Musical key estimation with the Krumhansl-Schmuckler probe-tone
// profiles: audio is folded into a 12-bin chroma vector (pitch-class
// energy aggregated over time), and the chroma is correlated against
// the empirically derived major/minor profiles in all 12 rotations.
// The highest correlation names the key.
//
// The probe-tone constants come from Krumhansl's listener experiments
// (how well each pitch class "fits" after a tonic context) and remain
// the standard baseline in the MIR literature — simple, key-finding
// accuracy competitive with far more complex models on tonal music,
// and cheap enough for realtime tracking.
//
// Usage: feed blocks with ProcessBlock as audio plays; GetKey() is the
// current best estimate, GetConfidence() the winning correlation
// margin. Reset() between songs. Analysis is offline-ish in nature —
// block sizes around 4096 at 75% overlap give stable results.
class KeyDetector {
public:
	explicit KeyDetector(int sample_rate = 44100);
	~KeyDetector();

	// Accumulate one block of mono audio into the chroma statistics.
	bool ProcessBlock(const float* audio, size_t frame_count);
	void Reset();

	// "A minor", "F# major", ... — empty string until enough evidence.
	std::string GetKey() const;
	// 0..1 — margin of the winning correlation over the runner-up.
	float GetConfidence() const;
	// Raw accumulated chroma, 0=C .. 11=B, for visualization.
	std::vector<float> GetChroma() const;

	std::string GetReport() const;

private:
	int sample_rate_;
	std::vector<float> chroma_;       // accumulated pitch-class energy
	std::vector<float> window_accum_; // input accumulation buffer
	std::unique_ptr<DSP::FFTEngine> fft_;
	std::vector<float> fft_input_;
	mutable std::string cached_key_;
	mutable float cached_confidence_ = 0.0f;
	mutable bool dirty_ = true;

	void AnalyzeFrame();
	void ComputeKey() const;
};

} // namespace XER::Audio::AnalysisAI
