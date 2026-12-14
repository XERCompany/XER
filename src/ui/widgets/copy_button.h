#ifndef XER_UI_WIDGETS_COPY_BUTTON_H
#define XER_UI_WIDGETS_COPY_BUTTON_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Copy button — the small clipboard affordance next to any value the
// user might need elsewhere: API keys, file paths, session IDs,
// command lines. Click copies; the glyph flips to a check for ~1.5s
// (the feedback window every implementation converged on — long
// enough to register, short enough the button is obviously reusable).
// The actual clipboard write is the host's job through the callback,
// keeping the widget platform-agnostic.
class CopyButton final : public Widget {
public:
    static std::shared_ptr<CopyButton> Create();

    // The string handed to the copy callback — set once at build time.
    void SetCopyText(std::string text) { copy_text_ = std::move(text); }
    void SetOnCopy(std::function<void(const std::string&)> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    CopyButton();

    std::string copy_text_;
    std::function<void(const std::string&)> on_copy_;
    double copied_clock_ = -1.0;  // seconds since the copy, -1 = idle
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_COPY_BUTTON_H
