#pragma once

#include "ui/widgets/badge.h"
#include "ui/widgets/button.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/label.h"
#include "ui/widgets/progress.h"
#include "ui/widgets/select.h"
#include "ui/widgets/text_input.h"
#include "ui/widgets/separator.h"

namespace XER::YouTube {
namespace W = UI::Widgets;
using UI::Layout::Rect;
using UI::Layout::Size;

class Panel final : public W::Widget {
   public:
    Panel();
    void Layout(const Rect& bounds) override;
    void Render(UI::Rendering::Renderer&, const UI::Theme::Tokens&) override;
    bool HandleEvent(const W::Event&) override { return false; }
    Size GetMinSize() const override { return {760, 440}; }
    Size GetPreferredSize() const override { return {1160, 604}; }
    Size GetMaxSize() const override { return {100000, 100000}; }

    static std::string_view Styles();
    Rect preview{};
    std::shared_ptr<W::TextInput> link;
    std::shared_ptr<W::Select> format;
    std::shared_ptr<W::Checkbox> rights;
    std::shared_ptr<W::Button> inspect, browse, download, cancel, show, hide, theme, open,
        studio, takeout;
    std::shared_ptr<W::Label> status, folder, hint;
    std::shared_ptr<W::Progress> progress;

   private:
    template <class T, class... Args>
    std::shared_ptr<T> Add(Args&&... args) {
        auto widget = std::make_shared<T>(std::forward<Args>(args)...);
        AddChild(widget);
        return widget;
    }
    std::shared_ptr<W::Badge> engine;
    std::shared_ptr<W::Label> title, urlLabel, formatLabel, folderLabel, permission, viewer;
    std::shared_ptr<W::Separator> line;
};

int CheckPanel(bool snapshot = false);
}  // namespace XER::YouTube
