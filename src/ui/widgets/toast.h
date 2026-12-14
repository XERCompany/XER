#ifndef XER_UI_WIDGETS_TOAST_H
#define XER_UI_WIDGETS_TOAST_H

#include <deque>
#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Toast stack — transient notification popups in the corner, driven
// by the documented consensus rules:
//
//  - never more than 3 visible at once (cognitive load; excess waits
//    in a queue rather than stacking to the ceiling)
//  - default lifetime ~5s, extended for longer text (reading time:
//    the user must be able to read the message twice)
//  - hovering or focusing a toast pauses its dismissal — disappearing
//    under the user's cursor is the classic toast sin
//  - critical failures don't auto-dismiss at all (transient is for
//    confirmations, not for errors that demand action)
//  - position is consistent: bottom-right, the least disruptive corner
//    for a left-to-right desktop app
//
// The widget is a manager: place it as a full-window overlay child and
// call Push() from anywhere. Severity tints the accent bar and icon.
class Toast final : public Widget {
public:
    enum class Severity { Info, Success, Warning, Error };

    struct Options {
        Options() : severity(Severity::Info) {}
        Severity severity;
        // Seconds before auto-dismiss; 0 picks the text-length default.
        // Negative means sticky (close button only) — use for errors
        // that demand action.
        double lifetime = 0.0;
        // Single inline action ("Undo" being the canonical case —
        // "never use a warning when you mean undo": reversible actions
        // fire immediately and offer reversal here instead of blocking
        // with a confirmation dialog).
        std::string action_label;
        std::function<void()> on_action;
    };

    static std::shared_ptr<Toast> Create();

    void Push(std::string title, std::string message, Options options = {});

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    Toast();

    struct Entry {
        std::string title;
        std::string message;
        Severity severity = Severity::Info;
        double lifetime = 5.0;   // negative = sticky
        double age = 0.0;
        double enter = 0.0;      // slide-in progress 0..1
        std::string action_label;
        std::function<void()> on_action;
    };

    static constexpr int kMaxVisible = 3;

    std::deque<Entry> visible_;
    std::deque<Entry> queued_;
    int hover_index_ = -1;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_TOAST_H
