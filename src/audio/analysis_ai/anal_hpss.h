#pragma once

#include "../dsp_algorithms/dsp_fft_engine.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace XER::Audio::AnalysisAI {

// Harmonic/percussive source separation (HPSS) by median filtering of
// the spectrogram — the Fitzgerald 2010 algorithm as popularized by
// librosa, still the standard low-cost baseline for separating the
// stable-pitch layer of music (voice, sustained instruments) from the
// transient layer (drums, attacks, consonants) before analysis or
// selective processing.
//
// The idea: harmonics form horizontal ridges in the spectrogram and
// percussive events vertical ones. Median-filtering each magnitude
// frame across TIME enhances horizontal structure; median-filtering
// across FREQUENCY enhances vertical structure. Comparing the two
// filtered versions per time-frequency cell yields soft masks that
// split the original STFT into harmonic and percussive parts.
//
// Typical uses in this codebase: onset detection that only hears drum
// transients, pitch analysis that ignores percussion, transient-only
// or tonal-only processing loops.
//
// Offline/block-oriented API: feed the whole signal in one or few
// large chunks, then read the separated outputs. Not a realtime
// streaming processor (median filtering over time needs the temporal
// context).
class HpssSeparator {
public:
	explicit HpssSeparator(int sample_rate = 44100);
	~HpssSeparator();

	// Run the separation. Both outputs are sized like the input after
	// the call. Kernel sizes are the median filter widths in frames
	// (time) and bins (frequency); 31/31 is the literature default at
	// 1024-hop512, scale proportionally for other rates.
	bool Separate(const float* audio, size_t frame_count,
	              std::vector<float>* harmonic_out,
	              std::vector<float>* percussive_out,
	              size_t time_kernel = 31, size_t freq_kernel = 31);

	std::string GetReport() const;

private:
	int sample_rate_;
	size_t frames_analyzed_ = 0;
};

} // namespace XER::Audio::AnalysisAI
