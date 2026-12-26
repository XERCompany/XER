#include "audio_edit/audio_document.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "audio_edit/audio_dsp.h"

namespace XER::VideoEditor::AudioEdit {
namespace {

constexpr std::size_t kNoSavedState = static_cast<std::size_t>(-1);

Range Clamp(Range r, std::int64_t frames) {
    r.begin = std::clamp<std::int64_t>(r.begin, 0, frames);
    r.end = std::clamp<std::int64_t>(r.end, r.begin, frames);
    return r;
}

}  // namespace

Pcm Pcm::Silence(int rate, int channels, std::int64_t frames) {
    Pcm out;
    out.sample_rate = rate;
    out.ch.assign(static_cast<std::size_t>(std::max(1, channels)),
                  std::vector<float>(static_cast<std::size_t>(
                                         std::max<std::int64_t>(0, frames)),
                                     0.0f));
    return out;
}

Pcm Slice(const Pcm& pcm, Range range) {
    const Range r = Clamp(range, pcm.Frames());
    Pcm out;
    out.sample_rate = pcm.sample_rate;
    for (const auto& lane : pcm.ch) {
        out.ch.emplace_back(lane.begin() + r.begin, lane.begin() + r.end);
    }
    return out;
}

AudioDocument::AudioDocument(Pcm pcm, std::string name)
    : pcm_(std::make_shared<Pcm>(std::move(pcm))), name_(std::move(name)) {
    if (pcm_->ch.empty()) *pcm_ = Pcm::Silence(pcm_->sample_rate, 2, 0);
}

void AudioDocument::SetPath(std::string path, std::string name) {
    path_ = std::move(path);
    name_ = std::move(name);
}

std::size_t AudioDocument::Edit::Bytes() const {
    return static_cast<std::size_t>(before.Frames() * before.Channels() +
                                    after.Frames() * after.Channels()) *
           sizeof(float);
}

Pcm& AudioDocument::Mutable() {
    // Snapshots are only taken on the owning thread, so the count can
    // drop concurrently but never grow: the worst case is a spare copy.
    if (pcm_.use_count() > 1) pcm_ = std::make_shared<Pcm>(*pcm_);
    return *pcm_;
}

void AudioDocument::Splice(std::int64_t start, std::int64_t remove,
                           const Pcm& insert) {
    Pcm& pcm = Mutable();
    for (std::size_t c = 0; c < pcm.ch.size(); ++c) {
        auto& lane = pcm.ch[c];
        const auto& src = insert.ch[c];
        const auto at = lane.begin() + start;
        const std::int64_t n = static_cast<std::int64_t>(src.size());
        const std::int64_t common = std::min(remove, n);
        std::copy(src.begin(), src.begin() + common, at);
        if (n > remove) {
            lane.insert(at + common, src.begin() + common, src.end());
        } else if (remove > n) {
            lane.erase(at + common, at + remove);
        }
    }
}

void AudioDocument::Apply(const Edit& edit, bool forward) {
    const Pcm& in = forward ? edit.after : edit.before;
    const Pcm& out = forward ? edit.before : edit.after;
    if (edit.whole) {
        pcm_ = std::make_shared<Pcm>(in);
    } else {
        Splice(edit.start, out.Frames(), in);
    }
    markers_ = forward ? edit.markers_after : edit.markers_before;
    ++revision_;
}

void AudioDocument::Commit(Edit edit) {
    edit.markers_before = markers_;
    edit.markers_after = markers_;
    if (!edit.whole) {
        const std::int64_t old_end = edit.start + edit.before.Frames();
        const std::int64_t delta =
            edit.after.Frames() - edit.before.Frames();
        for (AudioMarker& m : edit.markers_after) {
            if (m.frame >= old_end) {
                m.frame += delta;
            } else if (m.frame > edit.start) {
                m.frame = std::min(m.frame,
                                   edit.start + edit.after.Frames());
            }
        }
    }
    Apply(edit, true);

    // A saved state on the redo branch being dropped can't be returned to.
    if (saved_cursor_ != kNoSavedState && saved_cursor_ > cursor_) {
        saved_cursor_ = kNoSavedState;
    }
    history_.erase(history_.begin() + static_cast<std::ptrdiff_t>(cursor_),
                   history_.end());
    history_.push_back(std::move(edit));
    ++cursor_;

    std::size_t bytes = 0;
    for (const Edit& e : history_) bytes += e.Bytes();
    while (history_.size() > 1 && bytes > history_limit_) {
        bytes -= history_.front().Bytes();
        history_.pop_front();
        --cursor_;
        if (saved_cursor_ != kNoSavedState) {
            saved_cursor_ =
                saved_cursor_ == 0 ? kNoSavedState : saved_cursor_ - 1;
        }
    }
}

bool AudioDocument::Replace(const std::string& label, Range range,
                            Pcm with) {
    const Range r = Clamp(range, Frames());
    if (with.Channels() != Channels()) return false;
    if (r.Empty() && with.Frames() == 0) return false;
    Edit edit;
    edit.label = label;
    edit.start = r.begin;
    edit.before = Slice(*pcm_, r);
    with.sample_rate = SampleRate();
    edit.after = std::move(with);
    Commit(std::move(edit));
    return true;
}

bool AudioDocument::ReplaceAll(const std::string& label, Pcm with) {
    if (with.ch.empty() || with.sample_rate <= 0) return false;
    const double scale =
        static_cast<double>(with.sample_rate) / SampleRate();
    const std::int64_t frames = with.Frames();
    Edit edit;
    edit.label = label;
    edit.whole = true;
    edit.before = *pcm_;
    edit.after = std::move(with);
    Commit(std::move(edit));
    if (scale != 1.0) {
        for (AudioMarker& m : markers_) {
            m.frame = std::min<std::int64_t>(
                frames,
                std::llround(static_cast<double>(m.frame) * scale));
        }
        history_.back().markers_after = markers_;
    }
    return true;
}

bool AudioDocument::Process(const std::string& label, Range range,
                            ChannelMask mask, const ProcessFn& fn,
                            std::string* error) {
    const Range r = Clamp(range, Frames());
    if (r.Empty()) {
        if (error != nullptr) *error = "nothing selected";
        return false;
    }
    Pcm part = Slice(*pcm_, r);
    return ProcessPart(part, mask, fn, error) &&
           Replace(label, r, std::move(part));
}

bool AudioDocument::ProcessPart(Pcm& part, ChannelMask mask,
                                const ProcessFn& fn, std::string* error) {
    const auto fail = [error](const char* text) {
        if (error != nullptr) *error = text;
        return false;
    };
    const int channels = part.Channels();
    if (mask == ChannelMask::All || channels < 2) {
        if (!fn(part, error)) return false;
        if (part.Channels() != channels) {
            return fail("effect changed the channel count");
        }
    } else {
        const std::size_t c = mask == ChannelMask::Left ? 0 : 1;
        Pcm lane;
        lane.sample_rate = part.sample_rate;
        lane.ch.push_back(part.ch[c]);
        if (!fn(lane, error)) return false;
        if (lane.Channels() != 1 || lane.Frames() != part.Frames()) {
            return fail("this operation changes the length — select both "
                        "channels");
        }
        part.ch[c] = std::move(lane.ch[0]);
    }
    return true;
}

bool AudioDocument::Delete(Range range) {
    return !Clamp(range, Frames()).Empty() &&
           Replace("Delete", range,
                   Pcm::Silence(SampleRate(), Channels(), 0));
}

bool AudioDocument::Trim(Range range) {
    const Range r = Clamp(range, Frames());
    if (r.Empty() || r.Length() == Frames()) return false;
    // Replace() clamps markers onto the edit's edges; a trim shifts them.
    std::vector<AudioMarker> kept;
    for (const AudioMarker& m : markers_) {
        if (m.frame >= r.begin && m.frame <= r.end) {
            kept.push_back({m.frame - r.begin, m.name});
        }
    }
    if (!Replace("Trim", {0, Frames()}, Slice(*pcm_, r))) return false;
    markers_ = kept;
    history_.back().markers_after = std::move(kept);
    return true;
}

bool AudioDocument::Silence(Range range, ChannelMask mask) {
    return Process("Silence", range, mask, [](Pcm& p, std::string*) {
        for (auto& lane : p.ch) std::fill(lane.begin(), lane.end(), 0.0f);
        return true;
    });
}

bool AudioDocument::Paste(Range over, Pcm clip,
                          const std::string& label) {
    if (clip.Frames() == 0) return false;
    if (clip.sample_rate != SampleRate() &&
        !Resample(clip, SampleRate(), nullptr)) {
        return false;
    }
    SetChannelCount(clip, Channels());
    return Replace(label, over, std::move(clip));
}

void AudioDocument::AddMarker(std::int64_t frame, std::string name) {
    AudioMarker m{std::clamp<std::int64_t>(frame, 0, Frames()),
                  std::move(name)};
    const auto at = std::upper_bound(
        markers_.begin(), markers_.end(), m,
        [](const AudioMarker& a, const AudioMarker& b) {
            return a.frame < b.frame;
        });
    markers_.insert(at, std::move(m));
}

void AudioDocument::RemoveMarker(std::size_t index) {
    if (index < markers_.size()) {
        markers_.erase(markers_.begin() +
                       static_cast<std::ptrdiff_t>(index));
    }
}

bool AudioDocument::Undo() {
    if (!CanUndo()) return false;
    Apply(history_[--cursor_], false);
    return true;
}

bool AudioDocument::Redo() {
    if (!CanRedo()) return false;
    Apply(history_[cursor_++], true);
    return true;
}

std::string AudioDocument::UndoLabel() const {
    return CanUndo() ? history_[cursor_ - 1].label : std::string{};
}

std::string AudioDocument::RedoLabel() const {
    return CanRedo() ? history_[cursor_].label : std::string{};
}

std::vector<std::string> AudioDocument::HistoryLabels() const {
    std::vector<std::string> out;
    for (const Edit& e : history_) out.push_back(e.label);
    return out;
}

void AudioDocument::JumpTo(std::size_t cursor) {
    cursor = std::min(cursor, history_.size());
    while (cursor_ > cursor) Undo();
    while (cursor_ < cursor) Redo();
}

void PeakPyramid::Build(const Pcm& pcm) {
    levels_.assign(pcm.ch.size(), {});
    for (std::size_t c = 0; c < pcm.ch.size(); ++c) {
        const auto& lane = pcm.ch[c];
        std::vector<MinMax> base;
        base.reserve(lane.size() / kBase + 1);
        for (std::size_t i = 0; i < lane.size(); i += kBase) {
            const auto [lo, hi] = std::minmax_element(
                lane.begin() + static_cast<std::ptrdiff_t>(i),
                lane.begin() + static_cast<std::ptrdiff_t>(
                                   std::min<std::size_t>(lane.size(),
                                                         i + kBase)));
            base.push_back({*lo, *hi});
        }
        auto& levels = levels_[c];
        levels.push_back(std::move(base));
        while (levels.back().size() > 1024) {
            const auto& prev = levels.back();
            std::vector<MinMax> next;
            next.reserve(prev.size() / kFactor + 1);
            for (std::size_t i = 0; i < prev.size(); i += kFactor) {
                MinMax m = prev[i];
                const std::size_t stop =
                    std::min<std::size_t>(prev.size(), i + kFactor);
                for (std::size_t k = i + 1; k < stop; ++k) {
                    m.lo = std::min(m.lo, prev[k].lo);
                    m.hi = std::max(m.hi, prev[k].hi);
                }
                next.push_back(m);
            }
            levels.push_back(std::move(next));
        }
    }
}

void PeakPyramid::Query(const Pcm& pcm, int channel, double begin,
                        double end, float* lo, float* hi) const {
    *lo = *hi = 0.0f;
    if (channel < 0 || channel >= pcm.Channels()) return;
    const auto& lane = pcm.ch[static_cast<std::size_t>(channel)];
    const std::int64_t n = static_cast<std::int64_t>(lane.size());
    const std::int64_t a = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::floor(begin)), 0, n);
    const std::int64_t b = std::min(
        n, std::max<std::int64_t>(
               a + 1, static_cast<std::int64_t>(std::ceil(end))));
    if (a >= b) return;
    MinMax m{lane[static_cast<std::size_t>(a)],
             lane[static_cast<std::size_t>(a)]};
    if (b - a <= kBase * 2 ||
        static_cast<std::size_t>(channel) >= levels_.size()) {
        for (std::int64_t i = a; i < b; ++i) {
            const float v = lane[static_cast<std::size_t>(i)];
            m.lo = std::min(m.lo, v);
            m.hi = std::max(m.hi, v);
        }
    } else {
        const auto& levels = levels_[static_cast<std::size_t>(channel)];
        std::size_t level = 0;
        std::int64_t bucket = kBase;
        while (level + 1 < levels.size() && bucket * kFactor * 2 <= b - a) {
            ++level;
            bucket *= kFactor;
        }
        const auto& row = levels[level];
        const std::size_t last = std::min(
            row.size(), static_cast<std::size_t>((b - 1) / bucket + 1));
        for (std::size_t i = static_cast<std::size_t>(a / bucket); i < last;
             ++i) {
            m.lo = std::min(m.lo, row[i].lo);
            m.hi = std::max(m.hi, row[i].hi);
        }
    }
    *lo = m.lo;
    *hi = m.hi;
}

}  // namespace XER::VideoEditor::AudioEdit
