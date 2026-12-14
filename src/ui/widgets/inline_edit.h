#ifndef XER_UI_WIDGETS_INLINE_EDIT_H
#define XER_UI_WIDGETS_INLINE_EDIT_H

#include <functional>
#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Inline edit — click-to-edit text. Resting state renders as plain
// text with a hover treatment and a pencil affordance (neither always
// visible — a permanent edit icon on every value in a dense list is
// noise, per the Invoca design system). Clicking swaps in an input
// with identical metrics so the layout doesn't shift; Enter commits
// with a brief success flash, Escape reverts.
class InlineEdit final : public Widget {
public:
    static std::shared_ptr<InlineEdit> Create();

    void SetValue(std::string value);
    const std::string& GetValue() const { return value_; }
    void SetPlaceholder(std::string placeholder);
    void SetOnCommit(std::function<void(const std::string&)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    InlineEdit();

    void BeginEdit();
    void Commit();
    void Revert();

    std::string value_;
    std::string draft_;
    std::string placeholder_ = "Empty";
    bool editing_ = false;
    bool hovered_ = false;
    std::size_t caret_ = 0;
    // Success flash countdown after a commit (150ms per the reference
    // implementations).
    float flash_ = 0.0f;
    // Caret blink phase, reset on every edit interaction.
    float blink_clock_ = 0.0f;
    std::function<void(const std::string&)> on_commit_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_INLINE_EDIT_H
