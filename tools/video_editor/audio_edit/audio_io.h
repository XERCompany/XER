// Audio Editor I/O: decode any media file into a Pcm, encode a Pcm to
// disk, play one through the output device and record a new one.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio_edit/audio_document.h"

namespace XER::VideoEditor {
class IAudioSink;
}

namespace XER::VideoEditor::AudioEdit {

// Keeps the file's rate and channel count. `progress` gets 0..1 and stops
// the load by returning false.
bool LoadAudio(const std::string& utf8_path, Pcm* out,
               const std::function<bool(float)>& progress,
               std::string* error);

struct AudioFormat {
    const char* label;
    const char* extension;   // without the dot
    const char* codec;
    bool lossy;              // bit_rate applies
};
const std::vector<AudioFormat>& AudioFormats();
const AudioFormat* FormatForPath(const std::string& utf8_path);

// Encodes to a temporary sibling and renames, so a failed export never
// damages an existing file. kbps applies to lossy formats.
bool SaveAudio(const Pcm& pcm, const std::string& utf8_path,
               const AudioFormat& format, int kbps, std::string* error);

struct PeakLevels {
    float left = 0.0f;
    float right = 0.0f;
};

// Plays an immutable snapshot on its own thread; edits made meanwhile are
// heard after the next Play().
class AudioPlayer {
public:
    using SinkFactory =
        std::function<std::unique_ptr<IAudioSink>(std::string* error)>;

    // The default factory opens the system output; tests inject a fake.
    explicit AudioPlayer(SinkFactory factory = {});
    ~AudioPlayer();
    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;

    void Play(std::shared_ptr<const Pcm> pcm, Range range, bool loop);
    void Stop();
    bool Playing() const { return playing_; }
    std::int64_t Position() const { return position_; }
    PeakLevels Levels() const;
    void SetGainDb(float db);
    // Empty unless the last Play() ended on a device failure.
    std::string TakeError();

private:
    void Run(std::shared_ptr<const Pcm> pcm, Range range, bool loop);

    SinkFactory factory_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> playing_{false};
    std::atomic<std::int64_t> position_{0};
    std::atomic<float> level_l_{0.0f};
    std::atomic<float> level_r_{0.0f};
    std::atomic<float> gain_{1.0f};
    std::mutex error_mutex_;
    std::string error_;
};

// Records the default input (or, with loopback, what the system plays).
class AudioRecorder {
public:
    AudioRecorder();
    ~AudioRecorder();
    AudioRecorder(const AudioRecorder&) = delete;
    AudioRecorder& operator=(const AudioRecorder&) = delete;

    bool Start(bool loopback, std::string* error);
    // Stops and hands over everything captured.
    Pcm Stop();
    bool Recording() const;
    double Seconds() const;
    PeakLevels Levels() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace XER::VideoEditor::AudioEdit
