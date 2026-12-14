#ifndef XER_UI_WIDGETS_SHORTCUT_RECORDER_H
#define XER_UI_WIDGETS_SHORTCUT_RECORDER_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Shortcut recorder — the settings-input that captures a key chord:
// click to arm, press the combination, it records and displays as
// keycaps ("Ctrl+Shift+K"). The recorder-research rules implemented:
// standalone modifiers never commit (they wait for a key), Escape
// cancels the recording instead of recording, Backspace/Delete clears
// the stored shortcut, and conflicts against a forbidden list surface
// in red rather than silently accepting.
class ShortcutRecorder final : public Widget {
public:
    static std::shared_ptr<ShortcutRecorder> Create();

    void SetShortcut(std::string shortcut);  // "Ctrl+Shift+K" form
    const std::string& GetShortcut() const { return shortcut_; }
    void SetPlaceholder(std::string placeholder);
    // Chords that must not be assigned, same "Ctrl+Shift+K" form.
    void SetForbidden(std::vector<std::string> chords);
    void SetOnChange(std::function<void(const std::string&)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    ShortcutRecorder();

    std::string shortcut_;
    std::string placeholder_ = "Press shortcut";
    std::vector<std::string> forbidden_;
    bool recording_ = false;
    bool conflict_ = false;
    std::function<void(const std::string&)> on_change_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_SHORTCUT_RECORDER_H
