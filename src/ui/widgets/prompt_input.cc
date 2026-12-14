#include "prompt_input.h"

#include <algorithm>

#include "rendering/renderer.h"
#include "widgets/textarea.h"

namespace XER::UI::Widgets {

namespace {

constexpr float kPadX = 12.0f;
constexpr float kPadY = 8.0f;
constexpr float kActionRowHeight = 36.0f;
constexpr float kSendSize = 28.0f;

} // namespace

PromptInput::PromptInput() {
    textarea_ = std::make_shared<Textarea>();
    textarea_->SetSubmitOnEnter(true);
    textarea_->SetOnSubmit([this](const std::string& text) {
        if (on_submit_) {
            on_submit_(text);
        }
    });
    AddChild(textarea_);
}

void PromptInput::SetPlaceholder(std::string placeholder) {
    textarea_->SetPlaceholder(std::move(placeholder));
}

void PromptInput::SetText(std::string text) {
    textarea_->SetText(std::move(text));
}

const std::string& PromptInput::GetText() const {
    return textarea_->GetText();
}

void PromptInput::SetOnSubmit(std::function<void(const std::string&)> callback) {
    on_submit_ = std::move(callback);
}

void PromptInput::SetOnAttach(std::function<void()> callback) {
    on_attach_ = std::move(callback);
}

void PromptInput::ClearText() {
    textarea_->SetText({});
}

Layout::Rect PromptInput::SendRect() const {
    const auto b = GetBounds();
    return {b.Right() - kPadX - kSendSize,
            b.Bottom() - kPadY - kSendSize, kSendSize, kSendSize};
}

Layout::Rect PromptInput::AttachRect() const {
    const auto b = GetBounds();
    return {b.x + kPadX, b.Bottom() - kPadY - kSendSize, kSendSize, kSendSize};
}

void PromptInput::Submit() {
    if (on_submit_ && !textarea_->GetText().empty()) {
        on_submit_(textarea_->GetText());
    }
}

void PromptInput::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    renderer.FillRect(b, tokens.surface, tokens.radius_large);
    renderer.StrokeRect(b, textarea_->IsFocused() ? tokens.ring : tokens.border,
                        1.0f, tokens.radius_large);

    // Send button: accent-filled circle once there is anything to send,
    // ghosted outline while empty — the disabled state must read at a
    // glance, not only on click.
    const auto sr = SendRect();
    const bool armed = !textarea_->GetText().empty();
    const float radius = kSendSize * 0.5f;
    if (armed) {
        Theme::Color fill = tokens.accent;
        if (send_pressed_) {
            fill.a = 0.75f;
        } else if (send_hovered_) {
            fill.a = 0.9f;
        }
        renderer.FillRect(sr, fill, radius);
    } else {
        renderer.FillRect(sr, tokens.muted, radius);
    }
    // Paper-plane glyph: two strokes forming the send arrow.
    const Theme::Color glyph = armed ? tokens.accent_foreground : tokens.disabled;
    const float cx = sr.x + sr.width * 0.5f;
    const float cy = sr.y + sr.height * 0.5f;
    const float s = sr.width * 0.36f;
    renderer.DrawLine({cx - s * 0.7f, cy + s * 0.7f}, {cx + s * 0.75f, cy - s * 0.75f}, glyph, 1.6f);
    renderer.DrawLine({cx - s * 0.7f, cy + s * 0.7f}, {cx - s * 0.1f, cy + s * 0.15f}, glyph, 1.6f);

    // Attach button: paperclip hint as a simple rotated-rect glyph.
    const auto ar = AttachRect();
    if (attach_hovered_) {
        renderer.FillRect(ar, tokens.hover, radius);
    }
    const Theme::Color clip = tokens.muted;
    const float ax = ar.x + ar.width * 0.5f;
    const float ay = ar.y + ar.height * 0.5f;
    const float as = ar.width * 0.3f;
    renderer.StrokeRect({ax - as * 0.45f, ay - as * 0.8f, as * 0.9f, as * 1.5f},
                        clip, 1.4f, as * 0.4f);
}

void PromptInput::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
    textarea_->Layout({bounds.x + kPadX, bounds.y + kPadY,
                       bounds.width - 2.0f * kPadX,
                       bounds.height - 2.0f * kPadY - kActionRowHeight});
}

bool PromptInput::HandleEvent(const Event& event) {
    switch (event.type) {
        case Event::Type::MouseMove: {
            send_hovered_ = SendRect().Contains(event.position);
            attach_hovered_ = AttachRect().Contains(event.position);
            break;
        }
        case Event::Type::MouseDown: {
            if (SendRect().Contains(event.position)) {
                send_pressed_ = true;
                return true;
            }
            break;
        }
        case Event::Type::MouseUp:
        case Event::Type::Click: {
            const bool was_pressed = send_pressed_;
            send_pressed_ = false;
            if ((was_pressed || event.type == Event::Type::Click) &&
                SendRect().Contains(event.position)) {
                Submit();
                return true;
            }
            if (event.type == Event::Type::Click &&
                AttachRect().Contains(event.position)) {
                if (on_attach_) {
                    on_attach_();
                }
                return true;
            }
            break;
        }
        default:
            break;
    }
    return false;
}

void PromptInput::Tick(double dt_seconds) {
    Widget::Tick(dt_seconds);
}

} // namespace XER::UI::Widgets
