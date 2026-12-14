#ifndef XER_UI_WIDGETS_CHECKLIST_H
#define XER_UI_WIDGETS_CHECKLIST_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Checklist — the getting-started card: a progress header ("3 of 5
// complete") over rows that check off. The one rule the research is
// firm about: the denominator counts REQUIRED steps only — optional
// steps carry a badge and never move the bar. Rows with nothing to
// reveal render as plain text, never as dead buttons. Optional steps
// get an "optional" badge; completed rows strike through and dim.
class Checklist final : public Widget {
public:
    struct Item {
        std::string id;
        std::string title;
        std::string description;
        bool done = false;
        bool optional = false;
    };

    static std::shared_ptr<Checklist> Create();

    void SetTitle(std::string title);
    void SetItems(std::vector<Item> items);
    void SetItemDone(const std::string& id, bool done);
    const std::vector<Item>& GetItems() const { return items_; }
    void SetOnToggle(std::function<void(const std::string&, bool)> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    Checklist();

    std::string title_ = "Getting started";
    std::vector<Item> items_;
    int hovered_row_ = -1;
    // Animated progress fraction toward the true completion.
    float progress_anim_ = 0.0f;
    std::function<void(const std::string&, bool)> on_toggle_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_CHECKLIST_H
