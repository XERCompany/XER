#include "widgets/inline_edit.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kPadX = 8.0f;
constexpr float kPadY = 4.0f;
constexpr float kTextHeight = 18.0f;
constexpr float kHeight = kTextHeight + 2.0f * kPadY;
constexpr float kFlashSeconds = 0.15f;
constexpr float kBlinkPeriod = 0.53f;
} // namespace

InlineEdit::InlineEdit() {
    SetFocusable(true);
}

std::shared_ptr<InlineEdit> InlineEdit::Create() {
    return std::shared_ptr<InlineEdit>(new InlineEdit());
}

void InlineEdit::SetValue(std::string value) {
    value_ = std::move(value);
    Invalidate();
}

void InlineEdit::SetPlaceholder(std::string placeholder) {
    placeholder_ = std::move(placeholder);
    Invalidate();
}

void InlineEdit::SetOnCommit(std::function<void(const std::string&)> cb) {
    on_commit_ = std::move(cb);
}

void InlineEdit::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

void InlineEdit::BeginEdit() {
    if (editing_) return;
    editing_ = true;
    draft_ = value_;
    caret_ = draft_.size();
    blink_clock_ = 0.0f;
    Invalidate();
}

void InlineEdit::Commit() {
    if (!editing_) return;
    editing_ = false;
    std::string next = draft_;
    const auto first = next.find_first_not_of(" \t");
    const auto last = next.find_last_not_of(" \t");
    next = first == std::string::npos
        ? std::string()
        : next.substr(first, last - first + 1);
    if (!next.empty() && next != value_) {
        value_ = next;
        flash_ = kFlashSeconds;
        if (on_commit_) on_commit_(value_);
    }
    Invalidate();
}

void InlineEdit::Revert() {
    editing_ = false;
    Invalidate();
}

bool InlineEdit::HandleEvent(const Event& event) {
    if (!IsEnabled()) return false;
    switch (event.type) {
        case Event::Type::Click:
            if (!editing_) {
                BeginEdit();
                return true;
            }
            return true;
        case Event::Type::MouseMove: {
            const bool hov = GetBounds().Contains(event.position);
            if (hov != hovered_) {
                hovered_ = hov;
                Invalidate();
            }
            return hov;
        }
        case Event::Type::TextInput:
            if (!editing_) return false;
            for (char c : event.text) {
                draft_.insert(draft_.begin() +
                                  static_cast<std::ptrdiff_t>(caret_), c);
                ++caret_;
            }
            blink_clock_ = 0.0f;
            Invalidate();
            return true;
        case Event::Type::KeyDown:
            if (!editing_) {
                if (event.key == KeyCode::Enter || event.key == KeyCode::Space) {
                    BeginEdit();
                    return true;
                }
                return false;
            }
            switch (event.key) {
                case KeyCode::Enter:
                    Commit();
                    return true;
                case KeyCode::Escape:
                    Revert();
                    return true;
                case KeyCode::Backspace:
                    if (caret_ > 0) {
                        draft_.erase(caret_ - 1, 1);
                        --caret_;
                        blink_clock_ = 0.0f;
                        Invalidate();
                    }
                    return true;
                case KeyCode::ArrowLeft:
                    caret_ = caret_ > 0 ? caret_ - 1 : 0;
                    blink_clock_ = 0.0f;
                    Invalidate();
                    return true;
                case KeyCode::ArrowRight:
                    caret_ = std::min(caret_ + 1, draft_.size());
                    blink_clock_ = 0.0f;
                    Invalidate();
                    return true;
                case KeyCode::Home:
                    caret_ = 0;
                    blink_clock_ = 0.0f;
                    Invalidate();
                    return true;
                case KeyCode::End:
                    caret_ = draft_.size();
                    blink_clock_ = 0.0f;
                    Invalidate();
                    return true;
                default:
                    return false;
            }
        case Event::Type::Blur:
            // Losing focus mid-edit commits — the spreadsheet-form
            // convention; Escape is the explicit revert path.
            if (editing_) Commit();
            return false;
        default:
            return false;
    }
}

void InlineEdit::Tick(double dt_seconds) {
    if (flash_ > 0.0f) {
        flash_ -= static_cast<float>(dt_seconds);
        Invalidate();
    }
    if (editing_) {
        const int before = static_cast<int>(blink_clock_ / kBlinkPeriod);
        blink_clock_ += static_cast<float>(dt_seconds);
        if (static_cast<int>(blink_clock_ / kBlinkPeriod) != before) {
            Invalidate();
        }
    }
}

void InlineEdit::Render(Rendering::Renderer& renderer,
                        const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    Rendering::TextStyle style;
    style.size = 13.0f;
    style.color = tokens.foreground;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);

    // Success flash: a brief accent wash over the field after commit.
    if (flash_ > 0.0f) {
        Theme::Color flash_color = tokens.accent;
        flash_color.a = 0.25f * (flash_ / kFlashSeconds);
        renderer.FillRect(b, flash_color, tokens.radius_small);
    }

    if (!editing_) {
        // Resting state: hover treatment + pencil affordance.
        if (hovered_) {
            renderer.FillRect(b, tokens.hover, tokens.radius_small);
        }
        const bool empty = value_.empty();
        Rendering::TextStyle resting = style;
        if (empty) {
            resting.color = tokens.muted;
        }
        renderer.DrawText(empty ? placeholder_ : value_,
                          {b.x + kPadX, b.y + kPadY,
                           b.width - 2.0f * kPadX, kTextHeight},
                          resting);

        if (hovered_) {
            // Pencil affordance: a small diagonal stroke with a tip.
            const float px = b.x + b.width - 16.0f;
            const float py = b.y + b.height * 0.5f;
            const Theme::Color pencil{0.45f, 0.45f, 0.5f, 1.0f};
            renderer.DrawLine({px, py + 3.0f}, {px + 6.0f, py - 3.0f},
                              pencil, 1.6f);
            renderer.DrawLine({px, py + 3.0f}, {px + 1.5f, py + 3.5f},
                              pencil, 1.6f);
        }
        if (IsFocusRingVisible()) {
            renderer.StrokeRect(b, tokens.ring, 1.5f, tokens.radius_small);
        }
        return;
    }

    // Edit mode: same metrics, input chrome, draft text, blinking caret.
    renderer.FillRect(b, tokens.input, tokens.radius_small);
    renderer.StrokeRect(b, tokens.accent, 1.0f, tokens.radius_small);
    const float text_x = b.x + kPadX;
    renderer.DrawText(draft_, {text_x, b.y + kPadY,
                               b.width - 2.0f * kPadX, kTextHeight},
                      style);

    // Caret: measure the draft prefix for pixel placement; blinks at
    // the platform-standard ~1Hz with phase reset on interaction.
    const std::string prefix = draft_.substr(0, caret_);
    const float caret_x =
        text_x + (prefix.empty()
                      ? 0.0f
                      : renderer.MeasureText(prefix, style).width);
    const bool visible = static_cast<int>(blink_clock_ / kBlinkPeriod) % 2 == 0;
    if (visible) {
        renderer.DrawLine({caret_x, b.y + kPadY + 1.0f},
                          {caret_x, b.y + kPadY + kTextHeight - 1.0f},
                          tokens.foreground, 1.2f);
    }
}

Layout::Size InlineEdit::GetMinSize() const { return {60.0f, kHeight}; }

Layout::Size InlineEdit::GetPreferredSize() const { return {200.0f, kHeight}; }

Layout::Size InlineEdit::GetMaxSize() const { return {100000.0f, kHeight}; }

} // namespace XER::UI::Widgets
