// Offline DSP behind the Audio Editor: level, dynamics, restoration, time
// and pitch, generators and measurements. Every function works in place on
// a whole Pcm. Creative effects come from the shared xer.af.* registry
// (builtin_fx.cc) through ApplyRegistryFx, so the timeline, plug-ins and
// this editor offer one catalog.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "audio_edit/audio_document.h"

namespace XER::VideoEditor::AudioEdit {

double DbToLinear(double db);
double LinearToDb(double linear);   // floors at -144 dB

// ---- level ----
void Gain(Pcm& pcm, double db);
double SamplePeak(const Pcm& pcm);   // linear
// Scales so the sample peak lands on target_db. Silence is left alone.
bool NormalizePeak(Pcm& pcm, double target_db);
// Scales to an integrated loudness; the gain is reduced when it would push
// the true peak above ceiling_db. *applied_db reports the gain used.
bool NormalizeLoudness(Pcm& pcm, double target_lufs, double ceiling_db,
                       double* applied_db = nullptr);

enum class FadeShape { Linear, EqualPower, SCurve, Exponential };
void Fade(Pcm& pcm, bool fade_in, FadeShape shape);
void Reverse(Pcm& pcm);
void InvertPhase(Pcm& pcm);
void RemoveDc(Pcm& pcm);
void SwapChannels(Pcm& pcm);
void SetChannelCount(Pcm& pcm, int channels);
bool Resample(Pcm& pcm, int target_rate, std::string* error);

// ---- time and pitch ----
// factor 2.0 doubles the duration at the same pitch.
bool TimeStretch(Pcm& pcm, double factor, std::string* error);
// Shifts pitch, keeps the frame count.
bool PitchShift(Pcm& pcm, double semitones, std::string* error);

// ---- restoration ----
// Per-bin magnitude floor learned from a noise-only selection.
struct NoiseProfile {
    int sample_rate = 0;
    std::vector<float> floor;   // kNoiseFft / 2 + 1 bins
    bool Empty() const { return floor.empty(); }
};
inline constexpr int kNoiseFft = 2048;
bool LearnNoise(const Pcm& noise, NoiseProfile* out, std::string* error);
// amount 0..1 scales how far each noisy bin is attenuated, down to
// -reduction_db.
bool ReduceNoise(Pcm& pcm, const NoiseProfile& profile, double amount,
                 double reduction_db, std::string* error);
// Repairs isolated impulses by interpolating across them; returns how many
// were fixed. sensitivity 0..1.
int RemoveClicks(Pcm& pcm, double sensitivity);
// Spans quieter than threshold_db lasting at least min_silence seconds.
std::vector<Range> FindSilence(const Pcm& pcm, double threshold_db,
                               double min_silence);
// Shortens every such span to keep_seconds; returns the frames removed.
std::int64_t TruncateSilence(Pcm& pcm, double threshold_db,
                             double min_silence, double keep_seconds);

// ---- generators ----
enum class Waveform { Sine, Square, Saw, Triangle, WhiteNoise, PinkNoise };
Pcm GenerateTone(int rate, int channels, double seconds, Waveform wave,
                 double hz, double level_db);

// ---- effects catalog ----
bool ApplyRegistryFx(Pcm& pcm, const std::string& id,
                     const std::vector<float>& params, std::string* error);

// ---- measurements ----
struct LevelStats {
    double sample_peak_db = -144.0;
    double true_peak_db = -144.0;
    double rms_db = -144.0;
    double integrated_lufs = -70.0;
    double short_term_lufs = -70.0;    // highest 3 s window
    double momentary_lufs = -70.0;     // highest 400 ms window
    double dc_offset = 0.0;
    std::int64_t clipped_samples = 0;
};
LevelStats Measure(const Pcm& pcm);
// Averaged Hann spectrum in dBFS, fft_size / 2 + 1 bins.
std::vector<float> AverageSpectrum(const Pcm& pcm, int fft_size);

struct Spectrogram {
    int columns = 0;
    int bins = 0;                   // fft_size / 2 + 1
    int sample_rate = 0;
    std::vector<float> db;          // [column * bins + bin]
};
// One column per pixel over `range`; channels are averaged.
Spectrogram ComputeSpectrogram(const Pcm& pcm, Range range, int columns,
                               int fft_size);

}  // namespace XER::VideoEditor::AudioEdit
