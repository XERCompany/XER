// Audio Editor document: planar float PCM plus an undo history in which
// every edit is one primitive — "replace [start, start+n) with other
// samples". Cut, paste, effects and format changes all reduce to it, so
// undo/redo has a single code path and restores samples bit-exactly.
#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace XER::VideoEditor::AudioEdit {

struct Pcm {
    int sample_rate = 48000;
    std::vector<std::vector<float>> ch;   // one lane per channel

    int Channels() const { return static_cast<int>(ch.size()); }
    std::int64_t Frames() const {
        return ch.empty() ? 0 : static_cast<std::int64_t>(ch[0].size());
    }
    double Seconds() const {
        return sample_rate > 0
                   ? static_cast<double>(Frames()) / sample_rate : 0.0;
    }
    static Pcm Silence(int rate, int channels, std::int64_t frames);
};

struct Range {
    std::int64_t begin = 0;
    std::int64_t end = 0;
    std::int64_t Length() const { return end > begin ? end - begin : 0; }
    bool Empty() const { return end <= begin; }
};

struct AudioMarker {
    std::int64_t frame = 0;
    std::string name;
};

enum class ChannelMask { All, Left, Right };

Pcm Slice(const Pcm& pcm, Range range);

class AudioDocument {
public:
    // Runs on a copy of the selected range; may change its length but not
    // its channel count. False leaves the document untouched.
    using ProcessFn = std::function<bool(Pcm&, std::string* error)>;

    explicit AudioDocument(Pcm pcm, std::string name = "Untitled");

    const Pcm& Data() const { return *pcm_; }
    // Immutable view for the player and worker threads: the next edit
    // clones the samples instead of mutating a shared buffer.
    std::shared_ptr<const Pcm> Snapshot() const { return pcm_; }
    int SampleRate() const { return pcm_->sample_rate; }
    int Channels() const { return pcm_->Channels(); }
    std::int64_t Frames() const { return pcm_->Frames(); }
    double Seconds() const { return pcm_->Seconds(); }
    std::uint64_t Revision() const { return revision_; }

    const std::string& Name() const { return name_; }
    const std::string& Path() const { return path_; }
    void SetPath(std::string path, std::string name);
    bool Dirty() const { return cursor_ != saved_cursor_; }
    void MarkSaved() { saved_cursor_ = cursor_; }

    bool Replace(const std::string& label, Range range, Pcm with);
    // May change the rate or the channel count.
    bool ReplaceAll(const std::string& label, Pcm with);
    bool Process(const std::string& label, Range range, ChannelMask mask,
                 const ProcessFn& fn, std::string* error = nullptr);
    // The masked half of Process() on a detached slice, so a worker thread
    // can run it and hand the result to Replace().
    static bool ProcessPart(Pcm& part, ChannelMask mask,
                            const ProcessFn& fn, std::string* error);

    bool Delete(Range range);
    bool Trim(Range range);
    bool Silence(Range range, ChannelMask mask = ChannelMask::All);
    // Converts rate/channels to the document's before inserting. A
    // non-empty `over` is replaced.
    bool Paste(Range over, Pcm clip, const std::string& label = "Paste");

    const std::vector<AudioMarker>& Markers() const { return markers_; }
    void AddMarker(std::int64_t frame, std::string name);
    void RemoveMarker(std::size_t index);

    bool CanUndo() const { return cursor_ > 0; }
    bool CanRedo() const { return cursor_ < history_.size(); }
    bool Undo();
    bool Redo();
    std::string UndoLabel() const;
    std::string RedoLabel() const;
    std::vector<std::string> HistoryLabels() const;
    std::size_t HistoryCursor() const { return cursor_; }
    void JumpTo(std::size_t cursor);
    void SetHistoryLimitBytes(std::size_t bytes) { history_limit_ = bytes; }

private:
    struct Edit {
        std::string label;
        std::int64_t start = 0;
        Pcm before;
        Pcm after;
        bool whole = false;   // format change: swap the entire buffer
        std::vector<AudioMarker> markers_before;
        std::vector<AudioMarker> markers_after;
        std::size_t Bytes() const;
    };

    Pcm& Mutable();
    void Splice(std::int64_t start, std::int64_t remove, const Pcm& insert);
    void Apply(const Edit& edit, bool forward);
    void Commit(Edit edit);

    std::shared_ptr<Pcm> pcm_;
    std::string name_;
    std::string path_;
    std::vector<AudioMarker> markers_;
    std::deque<Edit> history_;
    std::size_t cursor_ = 0;
    std::size_t saved_cursor_ = 0;
    std::size_t history_limit_ = std::size_t{1} << 30;
    std::uint64_t revision_ = 1;
};

// Min/max pyramid behind the waveform view: a column spanning any number
// of samples costs a handful of bucket reads.
class PeakPyramid {
public:
    void Build(const Pcm& pcm);
    void Query(const Pcm& pcm, int channel, double begin, double end,
               float* lo, float* hi) const;

private:
    struct MinMax { float lo, hi; };
    static constexpr std::int64_t kBase = 64;
    static constexpr std::int64_t kFactor = 4;
    // [channel][level][bucket]
    std::vector<std::vector<std::vector<MinMax>>> levels_;
};

}  // namespace XER::VideoEditor::AudioEdit
