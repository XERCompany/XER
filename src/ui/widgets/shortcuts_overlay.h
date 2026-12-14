#ifndef XER_UI_WIDGETS_SHORTCUTS_OVERLAY_H
#define XER_UI_WIDGETS_SHORTCUTS_OVERLAY_H

#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Shortcuts overlay — the "press ? for shortcuts" reference dialog
// (the Gmail/GitHub/Slack/Notion convention). A modal listing of the
// application's keyboard shortcuts, grouped by area.
//
// Design rules from the shortcuts-UX research: group by area rather
// than alphabetically (the reader looks for "the thing I do in the
// editor", not a word), keys drawn as individual chips so a chord
// reads as the presses it is, and the list must be fed from the same
// registration data that binds the keys — or it lies within a release.
// Escape/scrim closes.
class ShortcutsOverlay final : public Widget {
public:
    struct Entry {
        std::string action;   // "Play / pause"
        std::string keys;     // "Space", "Ctrl+S" — rendered as chips per +
    };
    struct Group {
        std::string area;     // "Transport", "Editor"
        std::vector<Entry> entries;
    };

    static std::shared_ptr<ShortcutsOverlay> Create();

    void SetGroups(std::vector<Group> groups);
    void Open();
    void Close();
    bool IsOpen() const { return open_; }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    ShortcutsOverlay();

    std::vector<Group> groups_;
    bool open_ = false;
    float scroll_ = 0.0f;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_SHORTCUTS_OVERLAY_H
