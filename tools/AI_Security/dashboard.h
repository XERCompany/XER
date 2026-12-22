#pragma once

#include "content/mve/mve_cctv.h"
#include "ui/core/ui_events.h"
#include "ui/widgets/badge.h"
#include "ui/widgets/button.h"
#include "ui/widgets/card.h"
#include "ui/widgets/label.h"
#include "ui/widgets/select.h"
#include "ui/widgets/separator.h"
#include "ui/widgets/stat_card.h"

#include <array>

namespace XER::Security {

namespace W = UI::Widgets;

class Dashboard final : public W::Widget {
public:
    Dashboard();
    void Update(const MVE::CctvSnapshot& snapshot, bool running, bool stopping,
                const std::string& error, const std::string& provider);
    void Layout(const UI::Layout::Rect& bounds, const UI::Theme::Tokens& tokens) override;
    void Layout(const UI::Layout::Rect& bounds) override;
    void Render(UI::Rendering::Renderer&, const UI::Theme::Tokens&) override {}
    bool HandleEvent(const W::Event& event) override;
    UI::Layout::Size GetMinSize() const override { return {930, 570}; }
    UI::Layout::Size GetPreferredSize() const override { return {1180, 720}; }
    UI::Layout::Size GetMaxSize() const override { return {100000, 100000}; }

    std::shared_ptr<W::Button> theme, refresh, detector, filter, clear_detector, clear_filter, start;
    std::shared_ptr<W::Select> source, provider;
    std::shared_ptr<W::Widget> Preview() const;
    std::shared_ptr<UI::Core::UiEventBus> Events();
    static std::string_view Styles();

private:
    class Video;
    std::shared_ptr<Video> video_;
    std::shared_ptr<W::Card> settings_;
    std::shared_ptr<W::Label> title_, subtitle_, status_, privacy_, active_provider_;
    std::shared_ptr<W::Badge> badge_;
    std::shared_ptr<W::Separator> divider_;
    std::array<std::shared_ptr<W::StatCard>, 4> counters_;
    bool running_ = false;
};

}  // namespace XER::Security
