#ifndef XER_UI_WIDGETS_TYPING_INDICATOR_H
#define XER_UI_WIDGETS_TYPING_INDICATOR_H

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Three-dot "assistant is composing" indicator. Dots bounce in a
// staggered sequence inside a bubble-shaped pill — the universal chat
// waiting affordance. Honors the system reduced-motion setting through
// the widget tree; when motion is reduced the dots pulse in opacity
// instead of translating.
class TypingIndicator final : public Widget {
public:
    TypingIndicator();

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override { SetBounds(bounds); }
    using Widget::Layout;
    // Display-only widget: never consumes input.
    bool HandleEvent(const Event&) override { return false; }
    void Tick(double dt_seconds) override;

    Layout::Size GetMinSize() const override { return {48.0f, 24.0f}; }
    Layout::Size GetPreferredSize() const override { return {56.0f, 28.0f}; }
    Layout::Size GetMaxSize() const override { return {72.0f, 40.0f}; }

private:
    double clock_ = 0.0;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_TYPING_INDICATOR_H
