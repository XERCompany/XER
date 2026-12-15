#include "text_input.h"
#include "ui/widgets/text_utf8.h"

#include <chrono>

#include <cmath>

#include <algorithm>
#include <utility>

#include "content/clipboard/clipboard.h"
#include "rendering/renderer.h"
#include "theme/tokens.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {
namespace {

using XER::UI::TextUtf8::IsContinuation;
using XER::UI::TextUtf8::NextCodePoint;
using XER::UI::TextUtf8::PreviousCodePoint;

constexpr std::size_t kMaxUndoSteps = 100;

} // namespace

TextInput::TextInput(std::string value) : value_(std::move(value)), caret_(value_.size()) {
    selection_anchor_ = caret_;
    SetFocusable(true);
}

const std::string& TextInput::GetValue() const {
    return value_;
}

void TextInput::SetValue(std::string value) {
    if (value_ == value) {
        return;
    }
    PushUndo();
    value_ = std::move(value);
    caret_ = value_.size();
    selection_anchor_ = caret_;
    coalesce_typing_ = false;
    NotifyValueChanged();
    RequestLayout();
}

void TextInput::SetOnValueChanged(
    std::function<void(const std::string&)> callback
) {
    on_value_changed_ = std::move(callback);
}

void TextInput::SetPlaceholder(std::string placeholder) {
    if (placeholder_ == placeholder) {
        return;
    }
    placeholder_ = std::move(placeholder);
    Invalidate();
}

void TextInput::SetPasswordMode(bool enabled) {
    if (password_mode_ == enabled) {
        return;
    }
    password_mode_ = enabled;
    Invalidate();
}

void TextInput::SetOnSubmit(std::function<void()> callback) {
    on_submit_ = std::move(callback);
}

void TextInput::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    auto bounds = GetBounds();
    // Error shake: critically visible without any dialog — decaying
    // oscillation, ~2.5 cycles over 400ms (the Stripe checkout pattern
    // for invalid input). Painted by translating the whole field.
    if (shake_clock_ < kShakeDuration) {
        const float t = static_cast<float>(shake_clock_ / kShakeDuration);
        const float envelope = (1.0f - t) * (1.0f - t);
        bounds.x += std::sin(static_cast<float>(shake_clock_) * 40.0f) *
            7.0f * envelope;
    }
    constexpr float kHorizontalPadding = 12.0f;
    const bool enabled = IsEnabled();
    const bool focused = IsFocused();
    // Recessed field: darker than surrounding panels in dark themes.
    renderer.FillRect(
        bounds,
        enabled ? tokens.input : tokens.secondary,
        tokens.radius_small
    );
    const Theme::Color border = !enabled
        ? tokens.border
        : focused ? tokens.ring
                  : (IsHovered() ? tokens.muted : tokens.border);
    renderer.StrokeRect(bounds, border, focused ? 1.5f : 1.0f,
                        tokens.radius_small);

    // CSS bridge: explicit author text properties win over theme —
    // same consumption contract as Button/Label.
    Theme::Color input_text = enabled ? tokens.foreground : tokens.disabled;
    Theme::Color caret_color = tokens.foreground;
    float input_size = tokens.font_body;
    std::string input_family;
    if (const auto computed = GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        if (css.text) input_text = *css.text;
        if (css.font_size) input_size = *css.font_size;
        if (css.font_family) input_family = *css.font_family;
        if (css.caret_color) caret_color = *css.caret_color;
    }
    Rendering::TextStyle style{
        input_text,
        input_size,
        400
    };
    style.family = input_family;
    const std::string display = DisplayText(value_);
    const auto text_bounds = CenteredTextRect(
        renderer, display, style, kHorizontalPadding);

    if (pending_caret_x_.has_value()) {
        caret_ = CaretIndexForX(*pending_caret_x_, renderer, text_bounds, style);
        selection_anchor_ = caret_;
        coalesce_typing_ = false;
        pending_caret_x_.reset();
    }

    // Horizontal scroll: keep the caret inside the visible text band when
    // the value is wider than the field.
    const float text_w = renderer.MeasureText(display, style).width;
    const float view_w = text_bounds.width;
    if (!focused || text_w <= view_w) {
        scroll_x_ = 0.0f;
    } else {
        const auto caret_prefix =
            DisplayText(std::string_view(value_).substr(0, caret_));
        const float caret_offset =
            renderer.MeasureText(caret_prefix, style).width;
        const float caret_px = caret_offset - scroll_x_;
        constexpr float kCaretSlop = 2.0f;
        if (caret_px < kCaretSlop) {
            scroll_x_ = std::max(0.0f, caret_offset - kCaretSlop);
        } else if (caret_px > view_w - kCaretSlop) {
            scroll_x_ += caret_px - (view_w - kCaretSlop);
        }
        scroll_x_ = std::clamp(scroll_x_, 0.0f,
                               std::max(0.0f, text_w - view_w));
    }

    const auto x_for = [&](std::size_t pos) {
        const auto prefix = DisplayText(std::string_view(value_).substr(0, pos));
        return std::clamp(
            text_bounds.x + renderer.MeasureText(prefix, style).width -
                scroll_x_,
            text_bounds.x,
            text_bounds.x + text_bounds.width
        );
    };

    // Clip text + caret to the field: long values must not paint outside
    // the rounded input box.
    renderer.PushClip(bounds);
    if (focused && HasSelection()) {
        const auto [begin, end] = SelectionRange();
        const float x0 = x_for(begin);
        const float x1 = x_for(end);
        Theme::Color highlight = tokens.accent;
        highlight.a = 0.35f;
        renderer.FillRect({x0, text_bounds.y, x1 - x0, text_bounds.height},
                          highlight, 0.0f);
    }
    if (value_.empty() && !placeholder_.empty()) {
        Rendering::TextStyle ph{tokens.muted, input_size, 400};
        ph.family = input_family;
        renderer.DrawText(placeholder_, text_bounds, ph);
    } else {
        renderer.DrawText(display,
                          Layout::Rect{text_bounds.x - scroll_x_,
                                       text_bounds.y,
                                       std::max(view_w + scroll_x_,
                                                text_w + 4.0f),
                                       text_bounds.height},
                          style);
    }

    if (focused && CaretVisible()) {
        const float caret_x = x_for(caret_);
        renderer.DrawLine(
            {caret_x, text_bounds.y},
            {caret_x, text_bounds.y + text_bounds.height},
            caret_color,
            1.0f
        );
    }
    renderer.PopClip();

    RenderFocusRing(renderer, tokens, tokens.radius_small);
}

void TextInput::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

void TextInput::Tick(double dt_seconds) {
    if (shake_clock_ < kShakeDuration) {
        shake_clock_ += dt_seconds;
        Invalidate();
    }
    if (!IsFocused()) {
        return;
    }
    constexpr double kBlinkHalfPeriod = 0.53;  // ~1 Hz platform standard
    const int prev_phase = static_cast<int>(blink_clock_ / kBlinkHalfPeriod);
    blink_clock_ += dt_seconds;
    if (static_cast<int>(blink_clock_ / kBlinkHalfPeriod) != prev_phase) {
        Invalidate();
    }
}

bool TextInput::CaretVisible() const {
    constexpr double kBlinkHalfPeriod = 0.53;
    return static_cast<int>(blink_clock_ / kBlinkHalfPeriod) % 2 == 0;
}

void TextInput::ResetBlink() {
    blink_clock_ = 0.0;
}

void TextInput::ShakeError() {
    shake_clock_ = 0.0;
    Invalidate();
}

bool TextInput::HandleEvent(const Event& event) {
    // Any interaction re-solidifies the caret: the blink phase restarts
    // visible so typing never lands on an invisible frame.
    ResetBlink();
    if (!IsEnabled()) {
        return false;
    }

    if (event.type == Event::Type::MouseDown &&
        event.mouse_button == MouseButton::Left && IsFocused()) {
        pending_caret_x_ = event.position.x;
        Invalidate();
        return true;
    }
    if (!IsFocused()) {
        return false;
    }

    if (event.type == Event::Type::TextInput) {
        InsertText(event.text);
        return !event.text.empty();
    }
    if (event.type != Event::Type::KeyDown) {
        return false;
    }

    if (event.is_ctrl && !event.is_alt &&
        HandleShortcut(event.key, event.is_shift)) {
        return true;
    }

    const bool extend = event.is_shift;
    switch (event.key) {
    case KeyCode::Backspace:
        if (HasSelection()) {
            const auto [begin, end] = SelectionRange();
            EraseRange(begin, end);
            return true;
        }
        if (caret_ > 0) {
            EraseRange(PreviousCodePoint(value_, caret_), caret_);
            return true;
        }
        return false;
    case KeyCode::Delete:
        if (HasSelection()) {
            const auto [begin, end] = SelectionRange();
            EraseRange(begin, end);
            return true;
        }
        if (caret_ < value_.size()) {
            EraseRange(caret_, NextCodePoint(value_, caret_));
            return true;
        }
        return false;
    case KeyCode::ArrowLeft:
        if (HasSelection() && !extend) {
            MoveCaret(SelectionRange().first, false);
            return true;
        }
        if (caret_ > 0) {
            MoveCaret(PreviousCodePoint(value_, caret_), extend);
            return true;
        }
        return false;
    case KeyCode::ArrowRight:
        if (HasSelection() && !extend) {
            MoveCaret(SelectionRange().second, false);
            return true;
        }
        if (caret_ < value_.size()) {
            MoveCaret(NextCodePoint(value_, caret_), extend);
            return true;
        }
        return false;
    case KeyCode::Home:
        MoveCaret(0, extend);
        return true;
    case KeyCode::End:
        MoveCaret(value_.size(), extend);
        return true;
    case KeyCode::Enter:
        if (on_submit_) {
            on_submit_();
            return true;
        }
        return false;
    default:
        return false;
    }
}

bool TextInput::HandleShortcut(KeyCode key, bool shift) {
    switch (key) {
    case KeyCode::A:
        selection_anchor_ = 0;
        caret_ = value_.size();
        coalesce_typing_ = false;
        Invalidate();
        return true;
    case KeyCode::C:
    case KeyCode::X: {
        // Never put a masked password on the clipboard.
        if (!HasSelection() || password_mode_) {
            return true;
        }
        const auto [begin, end] = SelectionRange();
        ::XER::Content::Clipboard::SetText(
            std::string_view(value_).substr(begin, end - begin));
        if (key == KeyCode::X) {
            EraseRange(begin, end);
        }
        return true;
    }
    case KeyCode::V: {
        std::string text;
        if (!::XER::Content::Clipboard::GetText(text)) {
            return true;
        }
        // Single-line field: drop line breaks.
        std::erase_if(text, [](char c) { return c == '\r' || c == '\n'; });
        coalesce_typing_ = false;
        InsertText(text);
        coalesce_typing_ = false;
        return true;
    }
    case KeyCode::Z:
        shift ? Redo() : Undo();
        return true;
    case KeyCode::Y:
        Redo();
        return true;
    default:
        return false;
    }
}

bool TextInput::HasSelection() const {
    return selection_anchor_ != caret_;
}

std::pair<std::size_t, std::size_t> TextInput::SelectionRange() const {
    return {std::min(selection_anchor_, caret_),
            std::max(selection_anchor_, caret_)};
}

bool TextInput::DeleteSelection() {
    if (!HasSelection()) {
        return false;
    }
    const auto [begin, end] = SelectionRange();
    value_.erase(begin, end - begin);
    caret_ = selection_anchor_ = begin;
    return true;
}

void TextInput::EraseRange(std::size_t begin, std::size_t end) {
    PushUndo();
    value_.erase(begin, end - begin);
    caret_ = selection_anchor_ = begin;
    coalesce_typing_ = false;
    NotifyValueChanged();
}

void TextInput::MoveCaret(std::size_t position, bool extend_selection) {
    caret_ = std::min(position, value_.size());
    if (!extend_selection) {
        selection_anchor_ = caret_;
    }
    coalesce_typing_ = false;
    Invalidate();
}

void TextInput::PushUndo() {
    undo_stack_.push_back({value_, caret_, selection_anchor_});
    if (undo_stack_.size() > kMaxUndoSteps) {
        undo_stack_.erase(undo_stack_.begin());
    }
    redo_stack_.clear();
}

bool TextInput::Undo() {
    if (undo_stack_.empty()) {
        return false;
    }
    redo_stack_.push_back({value_, caret_, selection_anchor_});
    EditState state = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    value_ = std::move(state.value);
    caret_ = std::min(state.caret, value_.size());
    selection_anchor_ = std::min(state.anchor, value_.size());
    coalesce_typing_ = false;
    NotifyValueChanged();
    return true;
}

bool TextInput::Redo() {
    if (redo_stack_.empty()) {
        return false;
    }
    undo_stack_.push_back({value_, caret_, selection_anchor_});
    EditState state = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    value_ = std::move(state.value);
    caret_ = std::min(state.caret, value_.size());
    selection_anchor_ = std::min(state.anchor, value_.size());
    coalesce_typing_ = false;
    NotifyValueChanged();
    return true;
}

Layout::Size TextInput::GetMinSize() const {
    return {80.0f, 36.0f};
}

Layout::Size TextInput::GetPreferredSize() const {
    return {160.0f, 36.0f};
}

Layout::Size TextInput::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

void TextInput::InsertText(const std::string& text) {
    if (text.empty()) {
        return;
    }
    // Undo coalescing is time-bounded: a pause longer than ~1s starts a
    // new undo unit even mid-word. Unbounded merging means one Ctrl+Z
    // after a long editing session erases minutes of typing — the
    // coalescing literature (Lexical, cascade-editor) caps bursts at
    // 500ms-1s for exactly this reason.
    const auto now = std::chrono::steady_clock::now();
    const bool burst_broken =
        now - last_type_time_ > std::chrono::milliseconds(1000);
    if (!coalesce_typing_ || HasSelection() || burst_broken) {
        PushUndo();
    }
    last_type_time_ = now;
    DeleteSelection();
    value_.insert(caret_, text);
    caret_ += text.size();
    selection_anchor_ = caret_;
    // A space ends the current undo word.
    coalesce_typing_ = text != " ";
    NotifyValueChanged();
}

std::string TextInput::DisplayText(std::string_view value) const {
    if (!password_mode_) {
        return std::string(value);
    }
    // One bullet per Unicode code point so the masked width tracks the
    // real text regardless of UTF-8 sequence length.
    std::string out;
    for (std::size_t i = 0; i < value.size();) {
        i = NextCodePoint(value, i);
        out += "\xE2\x80\xA2";  // U+2022 BULLET
    }
    return out;
}

void TextInput::NotifyValueChanged() {
    Invalidate();
    if (on_value_changed_) {
        on_value_changed_(value_);
    }
}

std::size_t TextInput::CaretIndexForX(
    float x,
    Rendering::Renderer& renderer,
    const Layout::Rect& text_bounds,
    const Rendering::TextStyle& style
) const {
    const float local_x = x - text_bounds.x + scroll_x_;
    if (local_x <= 0.0f) {
        return 0;
    }
    for (std::size_t pos = 0; pos <= value_.size();) {
        // Measure the *display* prefix (bullets in password mode) so click
        // hit-testing matches what is actually painted.
        const float width = renderer.MeasureText(
            DisplayText(std::string_view(value_).substr(0, pos)),
            style).width;
        if (width > local_x) {
            return pos == 0 ? 0 : PreviousCodePoint(value_, pos);
        }
        if (pos == value_.size()) {
            break;
        }
        pos = NextCodePoint(value_, pos);
    }
    return value_.size();
}

} // namespace XER::UI::Widgets
