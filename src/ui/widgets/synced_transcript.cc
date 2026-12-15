#include "widgets/synced_transcript.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kFontSize = 14.0f;
constexpr float kLineHeight = 26.0f;
constexpr float kWordGap = 6.0f;
constexpr float kPad = 10.0f;
} // namespace

SyncedTranscript::SyncedTranscript() {
    SetFocusable(true);
}

std::shared_ptr<SyncedTranscript> SyncedTranscript::Create() {
    return std::shared_ptr<SyncedTranscript>(new SyncedTranscript());
}

void SyncedTranscript::SetWords(std::vector<Word> words) {
    words_ = std::move(words);
    placed_.clear();
    Invalidate();
}

void SyncedTranscript::SetTime(float seconds) {
    if (time_ != seconds) {
        time_ = seconds;
        Invalidate();
    }
}

void SyncedTranscript::SetOnSeek(std::function<void(float)> cb) {
    on_seek_ = std::move(cb);
}

void SyncedTranscript::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

int SyncedTranscript::ActiveWord() const {
    // Binary search over start times — cheap even for book-length
    // transcripts.
    int lo = 0, hi = static_cast<int>(words_.size()) - 1, best = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (words_[mid].start <= time_) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}

bool SyncedTranscript::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;
    if (event.type == Event::Type::Click) {
        const auto& p = event.position;
        for (const auto& pl : placed_) {
            if (pl.rect.Contains(p)) {
                if (on_seek_) {
                    on_seek_(words_[pl.word_index].start);
                }
                return true;
            }
        }
        return false;
    }
    if (event.type == Event::Type::MouseWheel) {
        const auto b = GetBounds();
        if (!b.Contains(event.position)) return false;
        // Total content height from the last placed layout.
        float content = 0.0f;
        for (const auto& pl : placed_) {
            content = std::max(content, pl.rect.Bottom() - b.y + scroll_);
        }
        const float max_scroll = std::max(0.0f, content - b.height);
        scroll_ = std::clamp(
            scroll_ - static_cast<float>(event.wheel_delta) / 120.0f *
                          kLineHeight * 3.0f,
            0.0f, max_scroll);
        Invalidate();
        return true;
    }
    return false;
}

void SyncedTranscript::Render(Rendering::Renderer& renderer,
                              const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || words_.empty()) return;

    Rendering::TextStyle style;
    style.size = kFontSize;
    style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);

    // Wrap words into lines, caching placements for hit-testing.
    if (last_layout_width_ != b.width || placed_.size() != words_.size()) {
        placed_.clear();
        float x = b.x + kPad;
        float y = b.y + kPad;
        for (std::size_t i = 0; i < words_.size(); ++i) {
            const float ww =
                renderer.MeasureText(words_[i].text, style).width;
            if (x + ww > b.x + b.width - kPad &&
                x > b.x + kPad) {
                x = b.x + kPad;
                y += kLineHeight;
            }
            placed_.push_back(
                {Layout::Rect{x, y, ww + 2.0f, kLineHeight},
                 static_cast<int>(i)});
            x += ww + kWordGap;
        }
        last_layout_width_ = b.width;
    }

    const int active = ActiveWord();
    renderer.PushClip(b);

    for (const auto& pl : placed_) {
        Layout::Rect rect = pl.rect;
        rect.y -= scroll_;
        if (rect.Bottom() < b.y || rect.y > b.Bottom()) continue;

        const int i = pl.word_index;
        const auto& word = words_[i];

        Rendering::TextStyle word_style = style;
        if (active >= 0 && i < active) {
            // Past words: settled mid-dim.
            word_style.color = tokens.muted;
        } else if (i > active || active < 0) {
            // Upcoming: quieter still.
            word_style.color = tokens.muted;
            word_style.color.a *= 0.6f;
        }

        if (i == active) {
            // The active word sweeps a bright fill across itself at the
            // pace it's spoken: progress through the word's own time
            // window, clipped under the text.
            const float span = std::max(0.01f, word.end - word.start);
            const float progress =
                std::clamp((time_ - word.start) / span, 0.0f, 1.0f);

            // Base layer in muted, then the bright prefix clipped.
            Rendering::TextStyle dim = style;
            dim.color = tokens.muted;
            renderer.DrawText(word.text, rect, dim);

            const float fill_w = rect.width * progress;
            if (fill_w > 0.5f) {
                renderer.PushClip(Layout::Rect{rect.x, rect.y, fill_w,
                                               rect.height});
                Rendering::TextStyle lit = style;
                lit.weight = 600;
                lit.color = tokens.accent;
                renderer.DrawText(word.text, rect, lit);
                renderer.PopClip();
            }
        } else {
            renderer.DrawText(word.text, rect, word_style);
        }
    }
    renderer.PopClip();

    // Auto-scroll: keep the active line inside the middle band while
    // playing forward — a view moved by hand stays until the content
    // itself moves past its edge (the audio-ui scroll convention).
    if (active >= 0) {
        for (const auto& pl : placed_) {
            if (pl.word_index != active) continue;
            const float active_y = pl.rect.y - scroll_;
            if (active_y < b.y + kLineHeight ||
                active_y > b.Bottom() - 2.0f * kLineHeight) {
                const float want =
                    pl.rect.y - b.y - b.height * 0.4f;
                float content = 0.0f;
                for (const auto& q : placed_) {
                    content = std::max(content, q.rect.Bottom() - b.y + scroll_);
                }
                scroll_ = std::clamp(want, 0.0f,
                                     std::max(0.0f, content - b.height));
            }
            break;
        }
    }
}

Layout::Size SyncedTranscript::GetMinSize() const { return {160.0f, 80.0f}; }

Layout::Size SyncedTranscript::GetPreferredSize() const {
    return {420.0f, 200.0f};
}

Layout::Size SyncedTranscript::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
