#ifndef XER_UI_WIDGETS_SYNCED_TRANSCRIPT_H
#define XER_UI_WIDGETS_SYNCED_TRANSCRIPT_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Synced transcript — karaoke-style read-along: words highlight in
// lockstep with playback using word-level timestamps. Past words read
// dim, the active word fills with a sweep across its letters at the
// pace it's spoken, upcoming words wait muted. Clicking a word seeks
// the audio to its start. Active-word lookup is a binary search over
// start times so long transcripts stay cheap. Data model after the
// localmode synced transcript viewer; the sweep rendering after the
// karaoke word-highlight implementations.
class SyncedTranscript final : public Widget {
public:
    struct Word {
        std::string text;
        float start = 0.0f;
        float end = 0.0f;
    };

    static std::shared_ptr<SyncedTranscript> Create();

    void SetWords(std::vector<Word> words);
    void SetTime(float seconds);
    float GetTime() const { return time_; }
    void SetOnSeek(std::function<void(float)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    SyncedTranscript();

    // Index of the word containing time_, or -1 before the first word.
    int ActiveWord() const;
    // Word hit-testing needs the wrapped layout, which is measured
    // during Render and cached here.
    struct Placed {
        Layout::Rect rect;
        int word_index;
    };
    std::vector<Placed> placed_;
    float last_layout_width_ = -1.0f;

    std::vector<Word> words_;
    float time_ = 0.0f;
    float scroll_ = 0.0f;
    std::function<void(float)> on_seek_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_SYNCED_TRANSCRIPT_H
