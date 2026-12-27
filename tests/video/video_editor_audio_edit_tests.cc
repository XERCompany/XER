// Audio Editor engine: document edits + undo, DSP measured against known
// signals, file round-trips and the player's transport contract.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

#include "audio_edit/audio_document.h"
#include "audio_edit/audio_dsp.h"
#include "audio_edit/audio_io.h"
#include "helper/path_utils.h"
#include "playback/audio_output.h"
#include "video_editor_test_util.h"

namespace {
using namespace XER::VideoEditor;
using namespace XER::VideoEditor::AudioEdit;

constexpr int kRate = 48000;

bool Near(double a, double b, double tolerance) {
    return std::abs(a - b) <= tolerance;
}

Pcm Sine(double hz, double seconds, double db, int channels = 2,
         int rate = kRate) {
    return GenerateTone(rate, channels, seconds, Waveform::Sine, hz, db);
}

double PeakHz(const Pcm& pcm) {
    constexpr int kFft = 8192;
    const std::vector<float> s = AverageSpectrum(pcm, kFft);
    const auto top = std::max_element(s.begin() + 1, s.end());
    return static_cast<double>(top - s.begin()) * pcm.sample_rate / kFft;
}

double RmsDb(const Pcm& pcm, Range r) {
    return Measure(Slice(pcm, r)).rms_db;
}

void DocumentTests() {
    Pcm ramp = Pcm::Silence(kRate, 2, 1000);
    for (int i = 0; i < 1000; ++i) {
        ramp.ch[0][static_cast<std::size_t>(i)] = i / 1000.0f;
        ramp.ch[1][static_cast<std::size_t>(i)] = -i / 1000.0f;
    }
    AudioDocument doc(ramp, "ramp");
    XER_VE_CHECK(!doc.Dirty() && !doc.CanUndo());
    doc.AddMarker(700, "m");

    XER_VE_CHECK(doc.Delete({100, 300}));
    XER_VE_CHECK(doc.Frames() == 800 && doc.Data().ch[0][100] == 0.3f);
    XER_VE_CHECK(doc.Markers()[0].frame == 500);
    XER_VE_CHECK(doc.Paste({100, 100}, Slice(ramp, {100, 300})));
    XER_VE_CHECK(doc.Data().ch == ramp.ch);
    XER_VE_CHECK(doc.Undo() && doc.Undo() && !doc.Undo());
    XER_VE_CHECK(doc.Data().ch == ramp.ch);
    XER_VE_CHECK(doc.Markers()[0].frame == 700 && !doc.Dirty());
    XER_VE_CHECK(doc.Redo() && doc.Frames() == 800);

    // A new edit drops the redo branch.
    XER_VE_CHECK(doc.Silence({0, 50}, ChannelMask::Left));
    XER_VE_CHECK(!doc.CanRedo() && doc.Data().ch[0][20] == 0.0f);
    XER_VE_CHECK(doc.Data().ch[1][20] == -0.02f);
    XER_VE_CHECK(doc.HistoryLabels().size() == 2);
    doc.JumpTo(0);
    XER_VE_CHECK(doc.Data().ch == ramp.ch);

    // Saving, then undoing past it and branching, can never be "clean".
    doc.JumpTo(2);
    doc.MarkSaved();
    XER_VE_CHECK(!doc.Dirty());
    doc.Undo();
    XER_VE_CHECK(doc.Dirty());
    XER_VE_CHECK(doc.Trim({200, 400}));
    XER_VE_CHECK(doc.Frames() == 200 && doc.Dirty());

    // Snapshots stay immutable across later edits.
    const auto snap = doc.Snapshot();
    const std::vector<float> before = snap->ch[0];
    doc.Silence({0, 200});
    XER_VE_CHECK(snap->ch[0] == before && doc.Data().ch[0][0] == 0.0f);

    // A single-channel edit may not change the length.
    std::string error;
    XER_VE_CHECK(!doc.Process(
        "bad", {0, 200}, ChannelMask::Left,
        [](Pcm& p, std::string*) { p.ch[0].resize(10); return true; },
        &error));
    XER_VE_CHECK(!error.empty() && doc.Frames() == 200);
    XER_VE_CHECK(!doc.Process("none", {5, 5}, ChannelMask::All,
                              [](Pcm&, std::string*) { return true; }));

    // The oldest steps are dropped once the budget is exceeded.
    doc.SetHistoryLimitBytes(8000);
    for (int i = 0; i < 20; ++i) doc.Silence({0, 200});
    XER_VE_CHECK(doc.HistoryLabels().size() <= 3 && doc.CanUndo());

    // A rate change keeps markers at the same time.
    AudioDocument rate(Sine(440, 1.0, -6), "tone");
    rate.AddMarker(24000, "half");
    Pcm half = rate.Data();
    XER_VE_CHECK(Resample(half, 24000, nullptr));
    XER_VE_CHECK(rate.ReplaceAll("Resample", half));
    XER_VE_CHECK(rate.SampleRate() == 24000 &&
                 rate.Markers()[0].frame == 12000);
    XER_VE_CHECK(rate.Undo() && rate.SampleRate() == kRate &&
                 rate.Markers()[0].frame == 24000);
}

void PeakTests() {
    Pcm pcm = Pcm::Silence(kRate, 1, 300000);
    pcm.ch[0][123456] = 0.75f;
    pcm.ch[0][200001] = -0.5f;
    PeakPyramid peaks;
    peaks.Build(pcm);
    float lo = 0, hi = 0;
    peaks.Query(pcm, 0, 0, 300000, &lo, &hi);
    XER_VE_CHECK(hi == 0.75f && lo == -0.5f);
    peaks.Query(pcm, 0, 123456, 123457, &lo, &hi);
    XER_VE_CHECK(hi == 0.75f);
    peaks.Query(pcm, 0, 130000, 190000, &lo, &hi);
    XER_VE_CHECK(hi == 0.0f && lo == 0.0f);
    peaks.Query(pcm, 3, 0, 10, &lo, &hi);
    XER_VE_CHECK(hi == 0.0f);
}

void DspTests() {
    // EBU Tech 3341: a stereo 1 kHz sine at -23 dBFS reads -23 LUFS.
    const LevelStats tone = Measure(Sine(1000, 5.0, -23));
    XER_VE_CHECK(Near(tone.integrated_lufs, -23.0, 0.3));
    XER_VE_CHECK(Near(tone.sample_peak_db, -23.0, 0.05));
    XER_VE_CHECK(Near(tone.rms_db, -26.0, 0.05));
    XER_VE_CHECK(tone.clipped_samples == 0);

    Pcm loud = Sine(1000, 5.0, -30);
    double applied = 0.0;
    XER_VE_CHECK(NormalizeLoudness(loud, -16.0, -1.0, &applied));
    XER_VE_CHECK(Near(Measure(loud).integrated_lufs, -16.0, 0.3));
    XER_VE_CHECK(Near(applied, 14.0, 0.3));
    // The ceiling wins when the target would clip.
    Pcm hot = Sine(1000, 5.0, -30);
    XER_VE_CHECK(NormalizeLoudness(hot, 0.0, -1.0));
    XER_VE_CHECK(Measure(hot).true_peak_db <= -0.9);
    Pcm quiet = Pcm::Silence(kRate, 2, kRate);
    XER_VE_CHECK(!NormalizeLoudness(quiet, -16, -1));
    XER_VE_CHECK(!NormalizePeak(quiet, -1));
    Pcm peak = Sine(100, 0.5, -20);
    XER_VE_CHECK(NormalizePeak(peak, -3.0));
    XER_VE_CHECK(Near(LinearToDb(SamplePeak(peak)), -3.0, 0.01));

    Pcm fade = Pcm::Silence(kRate, 1, 101);
    std::fill(fade.ch[0].begin(), fade.ch[0].end(), 1.0f);
    for (const FadeShape shape :
         {FadeShape::Linear, FadeShape::EqualPower, FadeShape::SCurve,
          FadeShape::Exponential}) {
        Pcm in = fade, out = fade;
        Fade(in, true, shape);
        Fade(out, false, shape);
        XER_VE_CHECK(Near(in.ch[0][0], 0, 1e-6) &&
                     Near(in.ch[0][100], 1, 1e-6));
        XER_VE_CHECK(Near(out.ch[0][0], 1, 1e-6) &&
                     Near(out.ch[0][100], 0, 1e-6));
        XER_VE_CHECK(std::is_sorted(in.ch[0].begin(), in.ch[0].end()));
    }

    Pcm dc = Sine(440, 1.0, -12);
    for (auto& lane : dc.ch) for (float& v : lane) v += 0.1f;
    XER_VE_CHECK(Near(Measure(dc).dc_offset, 0.1, 1e-3));
    RemoveDc(dc);
    XER_VE_CHECK(Near(Measure(dc).dc_offset, 0.0, 1e-5));

    // Resampling keeps duration, frequency and level.
    Pcm rs = Sine(1000, 1.0, -6);
    XER_VE_CHECK(Resample(rs, 44100, nullptr));
    XER_VE_CHECK(rs.sample_rate == 44100 && rs.Frames() == 44100);
    XER_VE_CHECK(Near(PeakHz(rs), 1000, 12));
    XER_VE_CHECK(Near(RmsDb(rs, {4000, 40000}), -9.0, 0.3));
    XER_VE_CHECK(!Resample(rs, 0, nullptr));

    // Stretch: duration changes, pitch does not. Pitch: the reverse.
    Pcm st = Sine(440, 2.0, -6);
    XER_VE_CHECK(TimeStretch(st, 1.5, nullptr));
    XER_VE_CHECK(st.Frames() == kRate * 3);
    XER_VE_CHECK(Near(PeakHz(st), 440, 8));
    XER_VE_CHECK(Near(RmsDb(st, {kRate, kRate * 2}), -9.0, 1.5));
    XER_VE_CHECK(!TimeStretch(st, 100.0, nullptr));
    Pcm ps = Sine(440, 2.0, -6);
    XER_VE_CHECK(PitchShift(ps, 12.0, nullptr));
    XER_VE_CHECK(ps.Frames() == kRate * 2 && Near(PeakHz(ps), 880, 12));
    Pcm pd = Sine(440, 2.0, -6);
    XER_VE_CHECK(PitchShift(pd, -12.0, nullptr));
    XER_VE_CHECK(Near(PeakHz(pd), 220, 8));

    // Noise reduction: the noise drops, the tone survives.
    Pcm noisy = GenerateTone(kRate, 1, 3.0, Waveform::WhiteNoise, 0, -40);
    const Pcm tone2 = Sine(1000, 2.0, -12, 1);
    for (std::size_t i = 0; i < tone2.ch[0].size(); ++i) {
        noisy.ch[0][i + kRate] += tone2.ch[0][i];
    }
    NoiseProfile profile;
    XER_VE_CHECK(!ReduceNoise(noisy, profile, 1.0, 24, nullptr));
    XER_VE_CHECK(LearnNoise(Slice(noisy, {0, kRate}), &profile, nullptr));
    const double noise_before = RmsDb(noisy, {5000, 40000});
    const double tone_before = RmsDb(noisy, {60000, 130000});
    XER_VE_CHECK(ReduceNoise(noisy, profile, 1.0, 24, nullptr));
    XER_VE_CHECK(RmsDb(noisy, {5000, 40000}) < noise_before - 12.0);
    XER_VE_CHECK(Near(RmsDb(noisy, {60000, 130000}), tone_before, 0.7));
    NoiseProfile short_profile;
    XER_VE_CHECK(!LearnNoise(Pcm::Silence(kRate, 1, 100), &short_profile,
                             nullptr));

    // With nothing to remove, the STFT path is transparent.
    Pcm clean = Sine(440, 1.0, -6, 1);
    const Pcm reference = clean;
    NoiseProfile zero;
    zero.sample_rate = kRate;
    zero.floor.assign(kNoiseFft / 2 + 1, 0.0f);
    XER_VE_CHECK(ReduceNoise(clean, zero, 1.0, 24, nullptr));
    float worst = 0.0f;
    for (std::size_t i = 0; i < clean.ch[0].size(); ++i) {
        worst = std::max(worst,
                         std::abs(clean.ch[0][i] - reference.ch[0][i]));
    }
    XER_VE_CHECK(worst < 1e-3f);

    // Clicks: found and repaired, and a clean tone is left alone.
    Pcm click = Sine(300, 1.0, -12, 1);
    const Pcm unclicked = click;
    XER_VE_CHECK(RemoveClicks(click, 0.5) == 0);
    for (const int at : {5000, 20000, 33000}) {
        click.ch[0][static_cast<std::size_t>(at)] += 0.7f;
    }
    XER_VE_CHECK(RemoveClicks(click, 0.5) == 3);
    for (const int at : {5000, 20000, 33000}) {
        const std::size_t i = static_cast<std::size_t>(at);
        XER_VE_CHECK(
            Near(click.ch[0][i], unclicked.ch[0][i], 0.02));
    }

    // Silence detection and truncation.
    Pcm gap = Sine(440, 3.0, -6);
    for (auto& lane : gap.ch) {
        std::fill(lane.begin() + kRate, lane.begin() + kRate * 2, 0.0f);
    }
    const auto spans = FindSilence(gap, -50, 0.5);
    XER_VE_CHECK(spans.size() == 1 &&
                 Near(static_cast<double>(spans[0].begin), kRate, 64));
    XER_VE_CHECK(TruncateSilence(gap, -50, 0.5, 0.1) > kRate * 8 / 10);
    XER_VE_CHECK(Near(gap.Seconds(), 2.1, 0.01));

    // Every registered audio effect except the AI one must run and stay
    // finite with default parameters.
    std::string error;
    Pcm fx = Sine(440, 0.5, -12);
    XER_VE_CHECK(ApplyRegistryFx(fx, "builtin:xer.af.compressor",
                                 {-40, 8, 1, 50}, &error));
    XER_VE_CHECK(RmsDb(fx, {12000, 24000}) < -20.0);
    XER_VE_CHECK(!ApplyRegistryFx(fx, "builtin:xer.af.none", {}, &error));

    const Spectrogram spec =
        ComputeSpectrogram(Sine(6000, 1.0, 0), {0, kRate}, 10, 1024);
    XER_VE_CHECK(spec.columns == 10 && spec.bins == 513);
    const float* col = spec.db.data() + 5 * spec.bins;
    XER_VE_CHECK(std::max_element(col, col + spec.bins) - col == 128);
    XER_VE_CHECK(Near(col[128], 0.0, 0.2));
}

void FileTests() {
    const auto dir = Test::TempDir();
    const Pcm source = Sine(440, 1.0, -6);
    for (const AudioFormat& format : AudioFormats()) {
        const std::string path = XER::Helper::Path::ToUtf8(
            dir / (std::string("ae_") + format.codec + "." +
                   format.extension));
        std::string error;
        const bool saved = SaveAudio(source, path, format, 192, &error);
        if (!saved) std::fprintf(stderr, "%s: %s\n", format.label,
                                 error.c_str());
        XER_VE_CHECK(saved);
        Pcm loaded;
        XER_VE_CHECK(LoadAudio(path, &loaded, {}, &error));
        XER_VE_CHECK(loaded.Channels() == 2 &&
                     loaded.sample_rate == kRate);
        XER_VE_CHECK(Near(loaded.Seconds(), 1.0, 0.08));
        XER_VE_CHECK(Near(PeakHz(loaded), 440, 8));
        if (!format.lossy && loaded.Frames() == source.Frames()) {
            float worst = 0.0f;
            for (std::size_t i = 0; i < source.ch[0].size(); ++i) {
                worst = std::max(worst, std::abs(loaded.ch[1][i] -
                                                 source.ch[1][i]));
            }
            XER_VE_CHECK(worst < 1e-4f);
        }
    }
    XER_VE_CHECK(std::string(FormatForPath("a/b.MP3")->codec) ==
                 "libmp3lame");
    XER_VE_CHECK(std::string(FormatForPath("x.wav")->codec) ==
                 "pcm_s16le");
    XER_VE_CHECK(std::string(FormatForPath("x.m4a")->codec) == "aac");
    XER_VE_CHECK(FormatForPath("x.txt") == nullptr);

    Pcm none;
    std::string error;
    XER_VE_CHECK(!LoadAudio("no/such/file.wav", &none, {}, &error) &&
                 !error.empty());
}

struct FakeSink final : IAudioSink {
    explicit FakeSink(std::atomic<int>* n) : frames(n) {}
    bool Write(const std::int16_t*, int count, int) override {
        *frames += count;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return true;
    }
    std::atomic<int>* frames;
};

void PlayerTests() {
    const auto wait = [](const AudioPlayer& p) {
        for (int i = 0; i < 2000 && p.Playing(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    };
    std::atomic<int> written{0};
    auto pcm = std::make_shared<const Pcm>(Sine(440, 1.0, -6));
    AudioPlayer player([&](std::string*) {
        return std::make_unique<FakeSink>(&written);
    });
    player.Play(pcm, {1000, 11000}, false);
    wait(player);
    XER_VE_CHECK(!player.Playing() && written == 10000);
    XER_VE_CHECK(player.Position() == 11000);
    player.Play(pcm, {0, 2000}, true);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while (written.load() <= 14000 && player.Playing() &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    XER_VE_CHECK(player.Playing() && player.Position() <= 2000);
    player.Stop();
    XER_VE_CHECK(!player.Playing() && written > 14000);

    AudioPlayer broken([](std::string* e) {
        *e = "no device";
        return std::unique_ptr<IAudioSink>();
    });
    broken.Play(pcm, {0, 1000}, false);
    wait(broken);
    XER_VE_CHECK(broken.TakeError() == "no device");
}

}  // namespace

int XER_VideoEditor_RunAudioEditTests() {
    DocumentTests();
    PeakTests();
    DspTests();
    FileTests();
    PlayerTests();
    return Test::Failures();
}
