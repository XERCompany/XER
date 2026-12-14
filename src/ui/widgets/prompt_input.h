#ifndef XER_UI_WIDGETS_PROMPT_INPUT_H
#define XER_UI_WIDGETS_PROMPT_INPUT_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

class Textarea;

// AI-chat composer in the prompt-kit tradition: one rounded container
// holding a borderless auto-growing textarea, an action row with an
// attach button and a circular send button. Enter submits, Shift+Enter
// inserts a newline; the send affordance is disabled while the input is
// empty — the most-copied composer contract on the web.
class PromptInput final : public Widget {
public:
    PromptInput();

    void SetPlaceholder(std::string placeholder);
    void SetText(std::string text);
    const std::string& GetText() const;
    // Fired on Enter or send-button activation, with the current text.
    // The implementer decides whether to clear (ClearText convenience).
    void SetOnSubmit(std::function<void(const std::string&)> callback);
    // Fired when the attach (paperclip) button is activated.
    void SetOnAttach(std::function<void()> callback);
    void ClearText();

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;
    void Tick(double dt_seconds) override;

    Layout::Size GetMinSize() const override { return {180.0f, 84.0f}; }
    Layout::Size GetPreferredSize() const override { return {420.0f, 96.0f}; }
    Layout::Size GetMaxSize() const override { return {100000.0f, 220.0f}; }

private:
    std::shared_ptr<Textarea> textarea_;
    std::function<void(const std::string&)> on_submit_;
    std::function<void()> on_attach_;
    bool send_hovered_ = false;
    bool attach_hovered_ = false;
    bool send_pressed_ = false;
    Layout::Rect SendRect() const;
    Layout::Rect AttachRect() const;
    void Submit();
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_PROMPT_INPUT_H
