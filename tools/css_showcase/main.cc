// CSS showcase — visual proof of the src/content/css <-> src/ui bridge.
// Everything styled below is driven exclusively by the stylesheet;
// the C++ only builds the widget tree.
#include "ui/core/application.h"
#include "ui/core/window.h"
#include "ui/widgets/button.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/slider.h"
#include "ui/widgets/label.h"
#include "ui/widgets/widget.h"

#include <memory>

using namespace XER::UI;

namespace {

// Minimal vertical stack container — positions children top-down in
// Layout, honoring their CSS-driven margins and fixed extents.
class VStack final : public Widgets::Widget {
public:
    void Render(Rendering::Renderer&, const Theme::Tokens&) override {}

    void Layout(const Layout::Rect& bounds) override {
        SetBounds(bounds);
        float y = bounds.y;
        for (const auto& child : GetChildren()) {
            const auto& m = child->margin();
            float h = child->HasFixedHeight() ? child->FixedHeight() : 36.0f;
            float w = child->HasFixedWidth() ? child->FixedWidth()
                                             : bounds.width - m.left - m.right;
            child->Layout({bounds.x + m.left, y + m.top, w, h});
            y += m.top + h + m.bottom;
        }
    }

    bool HandleEvent(const Widgets::Event&) override { return false; }

    Layout::Size GetMinSize() const override { return {100.0f, 100.0f}; }
    Layout::Size GetPreferredSize() const override {
        return {400.0f, 500.0f};
    }
    Layout::Size GetMaxSize() const override {
        return {10000.0f, 10000.0f};
    }
};

}  // namespace

int main() {
    auto& app = Core::Application::Instance();
    if (!app.Initialize()) return 1;

    auto window = std::make_shared<Core::Window>();
    if (!window->Create("XER CSS Showcase", 520, 940)) return 1;

    auto root = std::make_shared<VStack>();

    auto title = std::make_shared<Widgets::Label>();
    title->SetText("CSS-driven widgets — zero C++ styling");
    title->AddStyleClass("title");
    root->AddChild(title);

    auto primary = std::make_shared<Widgets::Button>("Primary — hover me");
    primary->AddStyleClass("primary");
    root->AddChild(primary);

    auto dashed = std::make_shared<Widgets::Label>();
    dashed->SetText("border-style: dashed");
    dashed->AddStyleClass("dash-demo");
    root->AddChild(dashed);

    auto spaced = std::make_shared<Widgets::Label>();
    spaced->SetText("letter-spacing: 3px, hsl bg");
    spaced->AddStyleClass("space-demo");
    root->AddChild(spaced);

    auto tshadowed = std::make_shared<Widgets::Label>();
    tshadowed->SetText("text-shadow: offset copies");
    tshadowed->AddStyleClass("shadow-demo");
    root->AddChild(tshadowed);

    auto ellipsed = std::make_shared<Widgets::Label>();
    ellipsed->SetText("text-overflow ellipsis on a long truncated line");
    ellipsed->AddStyleClass("ellipsis-demo");
    root->AddChild(ellipsed);

    auto lineheight = std::make_shared<Widgets::Label>();
    lineheight->SetText("line-height: 32px spreads the line box");
    lineheight->AddStyleClass("lh-demo");
    root->AddChild(lineheight);

    auto minmaxed = std::make_shared<Widgets::Button>("min-width 300px clamps me wide");
    minmaxed->AddStyleClass("minmax-demo");
    root->AddChild(minmaxed);


    auto gradient = std::make_shared<Widgets::Label>();
    gradient->SetText("linear-gradient(135deg) background");
    gradient->AddStyleClass("gradient-demo");
    root->AddChild(gradient);

    auto glowing = std::make_shared<Widgets::Button>("XER glow");
    glowing->AddStyleClass("glow-demo");
    root->AddChild(glowing);

    auto pulsing = std::make_shared<Widgets::Button>("@keyframes pulse");
    pulsing->AddStyleClass("pulse-demo");
    root->AddChild(pulsing);

    auto shimmering = std::make_shared<Widgets::Button>("XER shimmer");
    shimmering->AddStyleClass("shimmer-demo");
    root->AddChild(shimmering);

    auto springy = std::make_shared<Widgets::Button>(
        "spring() timing — hover me");
    springy->AddStyleClass("spring-demo");
    root->AddChild(springy);

    auto envdemo = std::make_shared<Widgets::Label>();
    envdemo->SetText("@environment get(BRAND) + system(accent)");
    envdemo->AddStyleClass("env-demo");
    root->AddChild(envdemo);

    auto danger = std::make_shared<Widgets::Button>("Danger — class + vars");
    danger->AddStyleClass("danger");
    root->AddChild(danger);

    auto hero = std::make_shared<Widgets::Button>("Hero — #id wins normally");
    hero->SetStyleId("hero");
    root->AddChild(hero);

    auto important = std::make_shared<Widgets::Button>(
        "Important beats #id");
    important->SetStyleId("hero");
    important->AddStyleClass("important-demo");
    root->AddChild(important);

    auto disabled = std::make_shared<Widgets::Button>("Disabled — :disabled");
    disabled->SetEnabled(false);
    root->AddChild(disabled);

    auto bordered = std::make_shared<Widgets::Label>();
    bordered->SetText("border shorthand + border-radius on a label");
    bordered->AddStyleClass("card-ish");
    root->AddChild(bordered);

    auto serif = std::make_shared<Widgets::Label>();
    serif->SetText("font-family: Georgia via CSS");
    serif->AddStyleClass("serif-demo");
    root->AddChild(serif);

    auto shadowed = std::make_shared<Widgets::Label>();
    shadowed->SetText("box-shadow card");
    shadowed->AddStyleClass("shadow-card");
    root->AddChild(shadowed);

    auto underline = std::make_shared<Widgets::Label>();
    underline->SetText("text-decoration: underline");
    underline->AddStyleClass("under-demo");
    root->AddChild(underline);

    auto strike = std::make_shared<Widgets::Label>();
    strike->SetText("text-decoration: line-through");
    strike->AddStyleClass("strike-demo");
    root->AddChild(strike);

    auto centered = std::make_shared<Widgets::Label>();
    centered->SetText("text-align: center");
    centered->AddStyleClass("centered");
    root->AddChild(centered);

    auto responsive = std::make_shared<Widgets::Label>();
    responsive->SetText("shrink the window under 480px — I turn red (@media)");
    responsive->AddStyleClass("responsive");
    root->AddChild(responsive);

    auto upper = std::make_shared<Widgets::Button>("text-transform uppercase");
    upper->AddStyleClass("upper-demo");
    root->AddChild(upper);

    auto check = std::make_shared<Widgets::Checkbox>(true);
    check->AddStyleClass("teal-accent");
    root->AddChild(check);

    auto slider = std::make_shared<Widgets::Slider>();
    slider->AddStyleClass("teal-accent");
    root->AddChild(slider);

    window->SetContent(root);

    window->SetStyleSheet(R"css(
        :root {
            --brand: #7c3aed;
            --danger-bg: #dc2626;
            accent-color: var(--brand);
        }
        vstack { padding: 16px; }
        .title {
            color: #333333;
            font-size: 20px;
            margin: 8px 8px 16px 8px;
        }
        button {
            margin: 6px 12px;
            height: 40px;
            border-radius: 8px;
        }
        button:hover { opacity: 0.3; }
        button:active { opacity: 0.7; }
        .primary {
            background-color: var(--brand);
            color: #ffffff;
        }
        .danger {
            background-color: var(--danger-bg);
            color: #ffffff;
            width: 260px;
        }
        #hero {
            background-color: #0ea5e9;
            color: #ffffff;
            width: 300px;
        }
        .important-demo {
            background-color: #16a34a !important;
        }
        button:disabled {
            background-color: #d4d4d4;
            color: #737373;
        }
        .card-ish {
            margin: 14px 12px;
            border: 2px solid #7c3aed;
            border-radius: 12px;
            background-color: #faf5ff;
            color: #581c87;
            font-size: 13px;
        }
        .serif-demo {
            font-family: Georgia, serif;
            font-size: 17px;
            margin: 6px 12px;
            color: #1e3a5f;
        }
        .centered {
            text-align: center;
            font-size: 14px;
            margin: 6px 12px;
            color: #6d28d9;
        }
        .responsive {
            margin: 6px 12px;
            font-size: 13px;
            color: #166534;
        }
        .shadow-card {
            background-color: #ffffff;
            border-radius: 10px;
            box-shadow: 0 6px 14px rgba(30, 20, 60, 0.45);
            margin: 10px 12px;
            padding: 6px;
            color: #312e81;
        }
        .upper-demo {
            text-transform: uppercase;
            font-weight: 700;
        }
        .under-demo {
            text-decoration: underline;
            margin: 6px 12px;
            color: #1d4ed8;
        }
        .strike-demo {
            text-decoration-line: line-through;
            margin: 6px 12px;
            color: #9f1239;
        }
.dash-demo { border: 2px dashed #7c3aed; margin: 4px; padding: 4px; }
.space-demo { letter-spacing: 3px; background-color: hsl(210, 80%, 92%); color: hsl(210, 90%, 25%); margin: 4px; }
.shadow-demo { text-shadow: 2px 2px 0px rgba(124, 58, 237, 0.5); font-size: 16px; margin: 4px; }
.ellipsis-demo { text-overflow: ellipsis; width: 180px; overflow: hidden; background-color: #f1f5f9; margin: 4px; }
.lh-demo { line-height: 32px; margin: 4px; }
.minmax-demo { min-width: 300px; max-width: 320px; margin: 4px; }
        .teal-accent {
            accent-color: #0d9488;
            margin: 6px 12px;
        }
        @media (max-width: 480px) {
            .responsive {
                color: #dc2626;
                font-size: 16px;
            }
            .title { color: #7c3aed; }
        }
            .gradient-demo {
            background: linear-gradient(135deg, #7c3aed, #0ea5e9 60%, #22d3ee);
            color: #ffffff;
            border-radius: 10px;
            margin: 8px 12px;
            height: 36px;
        }
        .glow-demo {
            background-color: #7c3aed;
            color: #ffffff;
            -xer-glow: #7c3aed 18px 1.2;
        }
        @keyframes pulse {
            from { opacity: 0.35; }
            50% { opacity: 1.0; }
            to { opacity: 0.35; }
        }
        .pulse-demo {
            animation: pulse 2s infinite;
            background-color: #0ea5e9;
            color: #ffffff;
        }
        .shimmer-demo {
            background-color: #1f2937;
            color: #ffffff;
            -xer-shimmer: 2.4s;
        }
        .spring-demo {
            background-color: #16a34a;
            color: #ffffff;
            transition: opacity 0.9s spring(120 9);
        }
        .spring-demo:hover { opacity: 0.4; }
        @environment set(BRAND, #7c3aed);
        .env-demo {
            color: get(BRAND);
            outline-color: system(accent);
            border: 2px solid system(accent);
            border-radius: 6px;
            margin: 8px 12px;
        }
    )css");

    window->Show();
    return app.Run();
}
