#ifndef XER_UI_WIDGETS_CHAT_MESSAGE_H
#define XER_UI_WIDGETS_CHAT_MESSAGE_H

#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Chat bubble row in the prompt-kit / ChatGPT tradition: user messages
// align right in an accent-tinted bubble, assistant messages align left
// on a muted surface — never centered, never both the same color. The
// asymmetric alignment is the scannability backbone of every chat UI.
class ChatMessage final : public Widget {
public:
    enum class Role { User, Assistant, System };

    ChatMessage(std::string text, Role role = Role::User);

    void SetText(std::string text);
    const std::string& GetText() const { return text_; }
    void SetRole(Role role) { role_ = role; }
    Role GetRole() const { return role_; }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override { SetBounds(bounds); }
    using Widget::Layout;
    // Display-only widget: never consumes input.
    bool HandleEvent(const Event&) override { return false; }

    Layout::Size GetMinSize() const override { return {120.0f, 36.0f}; }
    Layout::Size GetPreferredSize() const override { return {420.0f, 48.0f}; }
    Layout::Size GetMaxSize() const override { return {100000.0f, 100000.0f}; }

private:
    // Word-wraps text into lines fitting max_width using the renderer's
    // measurement — width-driven wrapping, never a character count.
    std::vector<std::string> WrapLines(Rendering::Renderer& renderer,
                                       float max_width,
                                       const Rendering::TextStyle& style) const;
    std::string text_;
    Role role_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_CHAT_MESSAGE_H
