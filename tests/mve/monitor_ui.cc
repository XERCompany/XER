#include "dashboard.h"
#include "ui/widgets/widget_tree.h"
#include "ui/style/style_values.h"
#include "ui/rendering/image_fit.h"
#include "ui/theme/theme.h"
#include "content/css/computed_style.h"

#include <iostream>

using namespace XER;
namespace W = UI::Widgets;

#define CHECK(expr) do { if (!(expr)) { \
    std::cerr << "Monitor UI failed at " << __LINE__ << ": " #expr << '\n'; \
    return 1; \
} } while (false)

int main() {
    using UI::CSS::ApplyCssTextOverrides;
    using UI::CSS::ReadCssVisuals;
    UI::Rendering::TextStyle text;
    text.size = 20;
    XER::Content::CSS::ComputedStyle css;
    css.Set("line-height", "1.5");
    css.Set("direction", "rtl");
    css.Set("white-space", "nowrap");
    css.Set("text-overflow", "ellipsis");
    css.Set("text-indent", "0.5em");
    ApplyCssTextOverrides(css, &text);
    CHECK(text.line_height == 30 && text.rtl && text.nowrap && text.ellipsis && text.text_indent == 10);
    css.Set("font-size", "24px");
    css.Set("line-height", "125%");
    css.Set("direction", "ltr");
    css.Set("white-space", "pre-wrap");
    css.Set("text-overflow", "clip");
    css.Set("text-indent", "0");
    css.Set("border-style", "hidden");
    css.Set("border-width", "5px");
    ApplyCssTextOverrides(css, &text);
    CHECK(text.line_height == 30 && !text.rtl && !text.nowrap && !text.ellipsis && text.text_indent == 0);
    CHECK(ReadCssVisuals(css).stroke_width == 0.f);
    css.Set("line-height", "normal");
    ApplyCssTextOverrides(css, &text);
    CHECK(text.line_height == 0);
    CHECK(!UI::CSS::ParseLength("nan") && !UI::CSS::ParseLength("infpx"));
    const auto cover = UI::Rendering::FitImage({160, 90}, {0, 0, 90, 90}, 1);
    CHECK(cover.source.x == 35 && cover.source.width == 90 && cover.destination.height == 90);
    const auto contain = UI::Rendering::FitImage({160, 90}, {10, 10, 320, 320}, 2);
    CHECK(contain.destination.y == 80 && contain.destination.height == 180);

    auto panel = std::make_shared<Security::Dashboard>();
    panel->source->SetOptions({"Camera", "Test pattern"});
    panel->source->SetSelectedIndex(0);
    int clicks = 0;
    panel->start->SetOnClick([&] { ++clicks; });
    auto events = panel->Events();
    W::WidgetTree tree;
    tree.SetEventBus(events.get());
    tree.SetRoot(panel);
    tree.SetStyleSheet(Security::Dashboard::Styles());
    UI::Theme::Provider theme;
    for (auto variant : {UI::Theme::Variant::Light, UI::Theme::Variant::Dark}) {
        theme.SetVariant(variant);
        for (const auto size : {panel->GetMinSize(), panel->GetPreferredSize(), UI::Layout::Size{1920, 1080}}) {
            tree.Layout({0, 0, size.width, size.height}, theme.GetTokens());
            auto source = panel->source->GetBounds();
            auto button = panel->start->GetBounds();
            CHECK(source.width > 90 && button.height > 20 && button.Bottom() <= size.height);
            CHECK(source.x > panel->Preview()->GetBounds().Right());
            CHECK(panel->provider->GetBounds().Bottom() < button.Top());
            CHECK(source.Bottom() < panel->detector->GetBounds().Top());
        }
    }
    W::Event click;
    click.type = W::Event::Type::Click;
    click.mouse_button = W::MouseButton::Left;
    auto click_on = [&](const std::shared_ptr<W::Widget>& widget) {
        const auto rect = widget->GetBounds();
        click.position = {rect.x + 12, rect.y + 12};
        tree.HandleEvent(click);
    };
    click_on(panel->source);
    CHECK(panel->source->IsDropdownOpen());
    W::Event escape;
    escape.type = W::Event::Type::KeyDown;
    escape.key = W::KeyCode::Escape;
    tree.HandleEvent(escape);
    CHECK(!panel->source->IsDropdownOpen());
    click_on(panel->start);
    CHECK(clicks == 1);
    panel->Update({}, true, false, {}, "CPU");
    CHECK(!panel->source->IsEnabled() && !panel->detector->IsEnabled() && panel->start->IsEnabled());
    tree.HandleEvent(escape);
    CHECK(clicks == 2);
    panel->Update({}, true, true, {}, {});
    click_on(panel->start);
    CHECK(clicks == 2);
    panel->Update({}, false, false, {}, {});
    CHECK(panel->source->IsEnabled() && panel->start->IsEnabled());
    return 0;
}
