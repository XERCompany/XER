// WidgetStyleHost + UiRenderHost coverage: the XER::Content::CSS
// bridge mirrors a live widget tree, applies selectors/inline style /
// pseudo-state invalidation, and the render worker pool pre-spawns and
// checks out xer_engine_ui_render.exe processes (Windows only).

#include "content/css/stylesheet_parser.h"
#include <memory>
#include <string>
#include <string_view>

#include "core/render_host.h"
#include "rendering/renderer.h"
#include "rendering/render_stream.h"
#include "style/style_values.h"
#include "style/widget_style_host.h"
#include "test_harness.h"
#include "widgets/widget.h"
#include "widgets/widget_tree.h"

namespace {

using XER::UI::CSS::WidgetStyleHost;
using XER::UI::Widgets::Widget;
using XER::UI::Widgets::WidgetTree;

class CssBox final : public Widget {
public:
    explicit CssBox(std::string tag) : tag_(std::move(tag)) {}
    std::string_view GetStyleTag() const override { return tag_; }
    void Render(XER::UI::Rendering::Renderer&,
                const XER::UI::Theme::Tokens&) override {}
    void Layout(const XER::UI::Layout::Rect&) override {}
    bool HandleEvent(const XER::UI::Widgets::Event&) override {
        return false;
    }
    XER::UI::Layout::Size GetMinSize() const override { return {}; }
    XER::UI::Layout::Size GetPreferredSize() const override {
        return {};
    }
    XER::UI::Layout::Size GetMaxSize() const override { return {}; }

private:
    std::string tag_;
};

std::string ValueOf(const Widget& w, const char* prop) {
    const auto* v = w.StyleValue(prop);
    return v ? *v : std::string{};
}

XER_UI_TEST(StyleHost_AppliesTagClassDescendant) {
    auto root = std::make_shared<CssBox>("panel");
    auto btn = std::make_shared<CssBox>("button");
    btn->AddStyleClass("primary");
    root->AddChild(btn);

    WidgetStyleHost host;
    host.SetStyleSheet(
        "button { color: #112233 } "
        ".primary { font-size: 20px } "
        "panel .primary { border-color: rgb(255, 0, 0) }");
    const int n = host.Update(root);

    XER::UI::Test::ExpectEqual(2, n, "update count", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("#112233"),
                               ValueOf(*btn, "color"), "tag rule",
                               __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("20px"),
                               ValueOf(*btn, "font-size"),
                               "class rule", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("rgb(255, 0, 0)"),
                               ValueOf(*btn, "border-color"),
                               "descendant rule", __FILE__, __LINE__);
}

XER_UI_TEST(StyleHost_HoverRecalcsOnlyFlagged) {
    auto root = std::make_shared<CssBox>("panel");
    auto btn = std::make_shared<CssBox>("button");
    auto other = std::make_shared<CssBox>("label");
    root->AddChild(btn);
    root->AddChild(other);

    WidgetStyleHost host;
    host.SetStyleSheet(
        "button { color: #111111 } "
        "button:hover { color: #ffffff } "
        "label { color: #222222 }");
    host.Update(root);
    XER::UI::Test::ExpectEqual(std::string("#111111"),
                               ValueOf(*btn, "color"), "before hover",
                               __FILE__, __LINE__);

    btn->SetHovered(true);
    const int n = host.Update(root);
    // Conditional-pseudo evaluation flagged the button at first
    // resolve — only it is recalculated now.
    XER::UI::Test::ExpectEqual(1, n, "hover recalc count", __FILE__,
                             __LINE__);
    XER::UI::Test::ExpectEqual(std::string("#ffffff"),
                               ValueOf(*btn, "color"), "hover color",
                               __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("#222222"),
                               ValueOf(*other, "color"),
                               "sibling untouched", __FILE__, __LINE__);

    // No mutations → no work.
    XER::UI::Test::ExpectEqual(0, host.Update(root), "no-op update",
                             __FILE__, __LINE__);
}

XER_UI_TEST(StyleHost_InlineAndAttributeSelectors) {
    auto root = std::make_shared<CssBox>("panel");
    auto inp = std::make_shared<CssBox>("input");
    inp->SetStyleAttribute("type", "text");
    inp->SetInlineStyle("color", "green");
    root->AddChild(inp);

    WidgetStyleHost host;
    host.SetStyleSheet(
        "input { color: red } input[type=text] { border: 1px }");
    host.Update(root);

    // Inline beats the matched rule; the attribute selector adds a
    // second property.
    XER::UI::Test::ExpectEqual(std::string("green"),
                               ValueOf(*inp, "color"), "inline wins",
                               __FILE__, __LINE__);
    // The border shorthand expands to longhands at parse time (CSS
    // cascade semantics) — the computed style carries border-width,
    // not the shorthand itself.
    XER::UI::Test::ExpectEqual(std::string("1px"),
                               ValueOf(*inp, "border-width"), "attr match",
                               __FILE__, __LINE__);
}

XER_UI_TEST(StyleHost_ReparentKeepsIdentity) {
    auto root = std::make_shared<CssBox>("panel");
    auto a = std::make_shared<CssBox>("section");
    auto b = std::make_shared<CssBox>("aside");
    auto btn = std::make_shared<CssBox>("button");
    btn->AddStyleClass("hot");
    root->AddChild(a);
    root->AddChild(b);
    a->AddChild(btn);

    WidgetStyleHost host;
    host.SetStyleSheet("section .hot { color: red } "
                       "aside .hot { color: blue }");
    host.Update(root);
    XER::UI::Test::ExpectEqual(std::string("red"),
                               ValueOf(*btn, "color"), "under section",
                               __FILE__, __LINE__);

    // Reparent btn under `aside` — ancestor scope changes the match.
    a->RemoveChild(btn);
    b->AddChild(btn);
    host.Update(root);
    XER::UI::Test::ExpectEqual(std::string("blue"),
                               ValueOf(*btn, "color"), "under aside",
                               __FILE__, __LINE__);
}

XER_UI_TEST(StyleValues_ParseColorAndLength) {
    using XER::UI::CSS::ParseColor;
    using XER::UI::CSS::ParseLength;
    const auto c1 = ParseColor("#ff8000");
    XER::UI::Test::Expect(c1 && c1->r == 1.0f && c1->g > 0.4f &&
                              c1->g < 0.6f,
                          "#rrggbb", __FILE__, __LINE__);
    const auto c2 = ParseColor("rgb(0, 128, 255)");
    XER::UI::Test::Expect(c2 && c2->b == 1.0f, "rgb()", __FILE__,
                          __LINE__);
    const auto cmodern = ParseColor("rgb(255 0 0 / 50%)");
    XER::UI::Test::Expect(cmodern && cmodern->r == 1.0f &&
                              cmodern->a > 0.49f && cmodern->a < 0.51f,
                          "modern space/slash rgb", __FILE__, __LINE__);
    const auto cpct = ParseColor("rgb(100% 0% 0%)");
    XER::UI::Test::Expect(cpct && cpct->r == 1.0f,
                          "percent channels", __FILE__, __LINE__);
    const auto cmix = ParseColor("color-mix(in srgb, red, blue)");
    XER::UI::Test::Expect(cmix && cmix->r > 0.4f && cmix->r < 0.6f &&
                              cmix->b > 0.4f && cmix->b < 0.6f &&
                              cmix->g == 0.0f,
                          "color-mix 50/50", __FILE__, __LINE__);
    const auto tint = ParseColor("color-mix(in srgb, rgb(255,0,0) 25%, transparent)");
    XER_UI_EXPECT_TRUE(tint && tint->r == 1 && tint->a == 0.25f);
    XER_UI_EXPECT_TRUE(!ParseColor("color-mix(in srgb, red 25x%, blue)"));
    XER_UI_EXPECT_TRUE(!ParseColor("color-mix(in srgb, red nan%, blue)"));
    XER_UI_EXPECT_TRUE(!ParseColor("color-mix(in srgb, red 110%, blue)"));
    XER_UI_EXPECT_TRUE(!ParseColor("color-mix(in srgb, red, blue"));
    const auto cmixw = ParseColor("color-mix(in srgb, red 75%, blue)");
    XER::UI::Test::Expect(cmixw && cmixw->r > 0.7f && cmixw->b < 0.3f,
                          "color-mix weighted", __FILE__, __LINE__);
    const auto hwb1 = ParseColor("hwb(240 0% 0%)");
    XER::UI::Test::Expect(hwb1 && hwb1->b == 1.0f && hwb1->r == 0.0f,
                          "hwb pure blue hue", __FILE__, __LINE__);
    const auto hwb2 = ParseColor("hwb(0 100% 0%)");
    XER::UI::Test::Expect(hwb2 && hwb2->r == 1.0f && hwb2->g == 1.0f,
                          "hwb full whiteness is white", __FILE__, __LINE__);
    const auto c3 = ParseColor("white");
    XER::UI::Test::Expect(c3 && c3->r == 1.0f, "named", __FILE__,
                          __LINE__);
    XER::UI::Test::Expect(!ParseColor("bogus"), "reject", __FILE__,
                          __LINE__);
    const auto l1 = ParseLength("12px");
    XER::UI::Test::Expect(l1 && *l1 == 12.0f, "px", __FILE__, __LINE__);
    const auto l2 = ParseLength("12pt");
    XER::UI::Test::Expect(l2 && *l2 == 16.0f, "pt→px", __FILE__,
                          __LINE__);
    // calc(): arithmetic with unit conversion, operator precedence,
    // parentheses and nested calc; division by zero rejects.
    const auto k1 = ParseLength("calc(10px + 4px)");
    XER::UI::Test::Expect(k1 && *k1 == 14.0f, "calc add", __FILE__,
                          __LINE__);
    const auto k2 = ParseLength("calc(2px * 3 + 4px)");
    XER::UI::Test::Expect(k2 && *k2 == 10.0f, "calc precedence",
                          __FILE__, __LINE__);
    const auto k3 = ParseLength("calc((10px - 4px) / 2)");
    XER::UI::Test::Expect(k3 && *k3 == 3.0f, "calc parens", __FILE__,
                          __LINE__);
    const auto k4 = ParseLength("calc(12pt + calc(2px * 2))");
    XER::UI::Test::Expect(k4 && *k4 == 20.0f, "calc nested+units",
                          __FILE__, __LINE__);
    XER::UI::Test::Expect(!ParseLength("calc(4px / 0)"), "calc div0",
                          __FILE__, __LINE__);
    // hsl(): hue wrap-around, percent s/l.
    const auto h1 = ParseColor("hsl(0, 100%, 50%)");
    XER::UI::Test::Expect(h1 && h1->r == 1.0f && h1->g == 0.0f,
                          "hsl red", __FILE__, __LINE__);
    const auto h2 = ParseColor("hsl(480, 100%, 50%)");
    XER::UI::Test::Expect(h2 && h2->g == 1.0f && h2->r == 0.0f,
                          "hsl hue wrap", __FILE__, __LINE__);
}

XER_UI_TEST(WidgetTree_AutoStyleOnLayoutRender) {
    // WidgetTree drives Update() itself once a sheet is attached.
    auto root = std::make_shared<CssBox>("button");
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet("button { color: #abcdef }");
    tree.Layout({0, 0, 100, 40}, XER::UI::Theme::Tokens{});
    XER::UI::Test::ExpectEqual(std::string("#abcdef"),
                               ValueOf(*root, "color"),
                               "styled on layout", __FILE__, __LINE__);
}

XER_UI_TEST(RenderHost_WarmPoolCheckout) {
#ifdef _WIN32
    auto& host = XER::UI::Core::UiRenderHost::Instance();
    std::string err;
    const bool ok = host.EnsureWorkers(2, &err);
    // Pool semantics hold whenever spawning is possible; on machines
    // without the worker binary the call still fails gracefully.
    if (ok) {
        XER::UI::Test::Expect(host.WarmWorkerCount() >= 1,
                              "warm workers", __FILE__, __LINE__);
        auto r = host.CreateRemoteRenderer(0, &err);
        XER::UI::Test::Expect(r != nullptr, "checkout", __FILE__,
                              __LINE__);
        host.ShutdownAll();
        XER::UI::Test::ExpectEqual(0, host.WorkerCount(),
                                 "shutdown clean", __FILE__, __LINE__);
    }
#endif
}

XER_UI_TEST(RenderHost_CheckoutReleaseReturnsToPool) {
#ifdef _WIN32
    auto& host = XER::UI::Core::UiRenderHost::Instance();
    std::string err;
    if (!host.EnsureWorkers(1, &err)) {
        return;  // no worker binary — same graceful skip as above
    }
    const int warm_before = host.WarmWorkerCount();
    {
        auto renderer = host.CreateRemoteRenderer(0, &err);
        XER::UI::Test::Expect(renderer != nullptr, "checkout",
                              __FILE__, __LINE__);
        XER::UI::Test::Expect(host.WarmWorkerCount() < warm_before,
                              "worker checked out", __FILE__, __LINE__);
    }
    // ~StreamRenderer fires the release hook: the channel entry clears
    // in_use and the live worker goes back to the warm pool.
    XER::UI::Test::Expect(host.WarmWorkerCount() >= warm_before,
                          "worker released to pool", __FILE__,
                          __LINE__);
    host.ShutdownAll();
#endif
}

}  // namespace

namespace {

class LayerRecordingRenderer final : public XER::UI::Rendering::Renderer {
public:
    void BeginFrame(XER::UI::Layout::Rect) override {}
    void EndFrame() override {}
    void FillRect(XER::UI::Layout::Rect, XER::UI::Theme::Color, float) override {}
    void StrokeRect(XER::UI::Layout::Rect, XER::UI::Theme::Color, float, float) override {}
    void DrawLine(XER::UI::Layout::Point, XER::UI::Layout::Point,
                  XER::UI::Theme::Color, float) override {}
    void DrawText(std::string_view, XER::UI::Layout::Rect,
                  XER::UI::Rendering::TextStyle) override {}
    XER::UI::Layout::Size MeasureText(
        std::string_view text,
        XER::UI::Rendering::TextStyle style) const override {
        if (text.empty()) return {};
        return {static_cast<float>(text.size()) * 7.0f, style.size + 4.0f};
    }
    void PushLayer(float opacity, std::uint32_t blend, float blur) override {
        layer_opacities.push_back(opacity);
        (void)blend;
        (void)blur;
    }
    std::vector<float> layer_opacities;
    void SetTransform(float a, float, float, float d, float tx,
                      float ty) override {
        sets.push_back({a, d, tx, ty});
    }
    struct Affine {
        float a = 1.0f, d = 1.0f, tx = 0.0f, ty = 0.0f;
    };
    std::vector<Affine> sets;
};

}  // namespace

XER_UI_TEST(WidgetTree_OpacityTransitionInterpolates) {
    using XER::UI::Theme::Tokens;
    auto root = std::make_shared<CssBox>("div");
    auto child = std::make_shared<CssBox>("button");
    root->AddChild(child);
    child->SetBounds({0, 0, 100, 40});
    root->SetBounds({0, 0, 100, 40});
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet(
        "button { opacity: 1.0; transition: opacity 1s linear; }");
    tree.Layout({0, 0, 100, 40}, Tokens{});
    LayerRecordingRenderer r;

    // First paint initializes at the computed opacity, no animation.
    tree.Render(r, Tokens{});
    XER::UI::Test::Expect(r.layer_opacities.empty(),
                          "no layer at full opacity", __FILE__, __LINE__);

    // Retarget: opacity drops to 0 - the NEXT render starts the clock,
    // and a half-duration tick must land strictly between the endpoints.
    tree.SetStyleSheet(
        "button { opacity: 0.0; transition: opacity 1s linear; }");
    tree.Render(r, Tokens{});   // retarget frame, elapsed starts at 0
    tree.Tick(0.5);
    const std::size_t before = r.layer_opacities.size();
    tree.Render(r, Tokens{});
    XER::UI::Test::Expect(r.layer_opacities.size() > before,
                          "layer pushed mid-transition", __FILE__, __LINE__);
    if (!r.layer_opacities.empty()) {
        const float mid = r.layer_opacities.back();
        XER::UI::Test::Expect(mid > 0.05f && mid < 0.95f,
                              "mid-transition opacity interpolated",
                              __FILE__, __LINE__);
    }

    // Running the clock past the duration lands exactly on the target -
    // no layer at opacity 0 either (fully transparent skips layering
    // only when opacity is exactly 0... it still layers, but at 0).
    tree.Tick(1.0);
    tree.Render(r, Tokens{});
    if (!r.layer_opacities.empty()) {
        XER::UI::Test::Expect(r.layer_opacities.back() < 0.02f,
                              "converged to target", __FILE__, __LINE__);
    }
}

XER_UI_TEST(WidgetTree_TransformTransitionInterpolates) {
    using XER::UI::Theme::Tokens;
    auto root = std::make_shared<CssBox>("div");
    auto child = std::make_shared<CssBox>("button");
    root->AddChild(child);
    child->SetBounds({0, 0, 100, 40});
    root->SetBounds({0, 0, 100, 40});
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet(
        "button { transform: translate(0px,0px); transition: transform 1s linear; }");
    tree.Layout({0, 0, 100, 40}, Tokens{});
    LayerRecordingRenderer r;

    // First paint: initial transform, no animation yet.
    tree.Render(r, Tokens{});
    XER::UI::Test::Expect(!r.sets.empty(), "initial transform painted",
                          __FILE__, __LINE__);
    if (!r.sets.empty()) {
        XER::UI::Test::ExpectEqual(0.0f, r.sets.back().tx,
                                   "initial tx zero", __FILE__, __LINE__);
    }

    // Retarget: translate to (100,0) - after half the duration the
    // painted translation must sit strictly between the endpoints.
    tree.SetStyleSheet(
        "button { transform: translate(100px,0px); transition: transform 1s linear; }");
    tree.Render(r, Tokens{});   // retarget frame
    tree.Tick(0.5);
    r.sets.clear();
    tree.Render(r, Tokens{});
    if (!r.sets.empty()) {
        const float mid = r.sets.back().tx;
        XER::UI::Test::Expect(mid > 5.0f && mid < 95.0f,
                              "mid-transition tx interpolated",
                              __FILE__, __LINE__);
    }

    // Past the duration the affine lands exactly on the target.
    tree.Tick(1.0);
    r.sets.clear();
    tree.Render(r, Tokens{});
    if (!r.sets.empty()) {
        XER::UI::Test::Expect(r.sets.back().tx > 99.0f,
                              "converged to target tx", __FILE__, __LINE__);
    }
}

XER_UI_TEST(WidgetTree_MinMaxSizeClamps) {
    using XER::UI::Theme::Tokens;
    auto root = std::make_shared<CssBox>("div");
    auto child = std::make_shared<CssBox>("button");
    root->AddChild(child);
    WidgetTree tree;
    tree.SetRoot(root);
    // Narrower than the slot: min-width wins over the fill width.
    tree.SetStyleSheet("button { min-width: 300px; max-height: 20px; }");
    tree.Layout({0, 0, 100, 40}, Tokens{});
    // CssBox::Layout is a no-op, so drive the cell resolution funnel
    // directly: every real container reaches it through SetBounds.
    child->SetBounds({0, 0, 100, 40});
    XER::UI::Test::ExpectEqual(300.0f, child->GetBounds().width,
                               "min-width clamps fill", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(20.0f, child->GetBounds().height,
                               "max-height clamps fill", __FILE__, __LINE__);
    // Rule removal releases the constraint, restoring the fill size.
    tree.SetStyleSheet("button { margin: 0px; }");
    tree.Layout({0, 0, 100, 40}, Tokens{});
    child->SetBounds({0, 0, 100, 40});
    XER::UI::Test::ExpectEqual(100.0f, child->GetBounds().width,
                               "released min-width", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(40.0f, child->GetBounds().height,
                               "released max-height", __FILE__, __LINE__);
}

XER_UI_TEST(WidgetTree_PercentExtentsResolveAgainstCell) {
    using XER::UI::Theme::Tokens;
    auto root = std::make_shared<CssBox>("div");
    auto child = std::make_shared<CssBox>("button");
    root->AddChild(child);
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet("button { width: 50%; height: 25%; }");
    tree.Layout({0, 0, 200, 100}, Tokens{});
    child->SetBounds({0, 0, 200, 100});
    XER::UI::Test::ExpectEqual(100.0f, child->GetBounds().width,
                               "width 50% of 200 cell", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(25.0f, child->GetBounds().height,
                               "height 25% of 100 cell", __FILE__, __LINE__);
    // A length re-declaration replaces the percentage on the same axis.
    tree.SetStyleSheet("button { width: 80px; height: 25%; }");
    tree.Layout({0, 0, 200, 100}, Tokens{});
    child->SetBounds({0, 0, 200, 100});
    XER::UI::Test::ExpectEqual(80.0f, child->GetBounds().width,
                               "length replaces percent", __FILE__, __LINE__);
    // Rule removal releases both axes back to fill.
    tree.SetStyleSheet("button { margin: 0px; }");
    tree.Layout({0, 0, 200, 100}, Tokens{});
    child->SetBounds({0, 0, 200, 100});
    XER::UI::Test::ExpectEqual(200.0f, child->GetBounds().width,
                               "released width fills cell", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(100.0f, child->GetBounds().height,
                               "released height fills cell", __FILE__, __LINE__);
}

XER_UI_TEST(StyleHost_StructuralPseudos) {
    using XER::UI::Theme::Tokens;
    auto root = std::make_shared<CssBox>("div");
    auto first = std::make_shared<CssBox>("button");
    auto second = std::make_shared<CssBox>("button");
    auto label = std::make_shared<CssBox>("label");
    root->AddChild(first);
    root->AddChild(second);
    root->AddChild(label);
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet(
        "button:first-of-type { width: 111px; }"
        "button:last-of-type { height: 33px; }"
        "label:first-of-type { width: 55px; }"
        "button:nth-of-type(2) { width: 77px; }");
    tree.Layout({0, 0, 400, 200}, Tokens{});
    first->SetBounds({0, 0, 400, 200});
    second->SetBounds({0, 0, 400, 200});
    label->SetBounds({0, 0, 400, 200});
    XER::UI::Test::ExpectEqual(111.0f, first->GetBounds().width,
                               "first-of-type width", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(33.0f, second->GetBounds().height,
                               "last-of-type height", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(55.0f, label->GetBounds().width,
                               "label is first of its type", __FILE__, __LINE__);
    // second button is nth-of-type(2): width 77 wins over the 400 fill.
    XER::UI::Test::ExpectEqual(77.0f, second->GetBounds().width,
                               "nth-of-type width", __FILE__, __LINE__);
}

XER_UI_TEST(Keyframes_ParseAndSample) {
    const auto sheet = XER::Content::CSS::ParseStyleSheet(
        "@keyframes pulse {"
        "  from { opacity: 0; background-color: #000000; }"
        "  50% { opacity: 1; }"
        "  to { opacity: 0.5; background-color: #ffffff; }"
        "}"
        "button { animation: pulse 2s infinite; }");
    const auto it = sheet.keyframes.find("pulse");
    XER::UI::Test::ExpectEqual(true, it != sheet.keyframes.end(),
                              "keyframes table parsed", __FILE__, __LINE__);
    if (it == sheet.keyframes.end()) return;
    XER::UI::Test::ExpectEqual(3, static_cast<int>(it->second.size()),
                               "three stops", __FILE__, __LINE__);
    // Midpoint of from->50%: opacity interpolates to 0.5.
    float opacity = -1.0f;
    XER::UI::CSS::SampleKeyframes(it->second, 0.25f, &opacity, nullptr);
    XER::UI::Test::ExpectEqual(0.5f, opacity,
                               "opacity lerps between stops",
                               __FILE__, __LINE__);
    // Fill channel: black at 0, white at 1 — midpoint gray.
    XER::UI::Theme::Color fill{};
    XER::UI::CSS::SampleKeyframes(it->second, 0.5f, nullptr, &fill);
    XER::UI::Test::ExpectEqual(0.5f, fill.r,
                               "fill lerps at midpoint", __FILE__, __LINE__);
    // Animation shorthand on the rule bound name+duration+infinite.
    const auto& decls = sheet.rules.front().declarations;
    bool saw_animation = false;
    for (const auto& d : decls)
        if (d.property == "animation") saw_animation = true;
    XER::UI::Test::ExpectEqual(true, saw_animation, "animation declaration kept",
                              __FILE__, __LINE__);
}

XER_UI_TEST(Keyframes_TransformSampling) {
    const auto sheet = XER::Content::CSS::ParseStyleSheet(
        "@keyframes slide {"
        "  from { transform: translate(0px,0px); }"
        "  to { transform: translate(100px,50px) scale(2); }"
        "}");
    const auto it = sheet.keyframes.find("slide");
    XER::UI::Test::ExpectEqual(true, it != sheet.keyframes.end(),
                              "slide keyframes parsed", __FILE__, __LINE__);
    if (it == sheet.keyframes.end()) return;
    float tx = -1.0f, ty = -1.0f, sx = -1.0f, sy = -1.0f;
    XER::UI::CSS::SampleKeyframes(it->second, 0.5f, nullptr, nullptr,
                                  &tx, &ty, &sx, &sy);
    XER::UI::Test::ExpectEqual(50.0f, tx, "tx lerps at midpoint",
                               __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(25.0f, ty, "ty lerps at midpoint",
                               __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(1.5f, sx, "scale lerps at midpoint",
                               __FILE__, __LINE__);
}

XER_UI_TEST(XerEnvironment_SetGetAndSystem) {
    const auto sheet = XER::Content::CSS::ParseStyleSheet(
        "@environment set(BRAND, #112233);"
        "@environment set(PAD, 18px);"
        "button { background-color: get(BRAND); width: get(PAD);"
        "  outline-color: system(accent); }");
    XER::UI::Test::ExpectEqual(2, static_cast<int>(sheet.environment.size()),
                               "two environment entries", __FILE__, __LINE__);
    const auto& decls = sheet.rules.front().declarations;
    std::string bg, width, outline;
    for (const auto& d : decls) {
        if (d.property == "background-color") bg = d.value;
        if (d.property == "width") width = d.value;
        if (d.property == "outline-color") outline = d.value;
    }
    XER::UI::Test::ExpectEqual(std::string("#112233"), bg,
                               "get() substitutes the env value",
                               __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("18px"), width,
                               "get() substitutes lengths too",
                               __FILE__, __LINE__);
    // system(accent) resolves to a hex color on Windows.
    XER::UI::Test::ExpectEqual(true, !outline.empty() && outline[0] == '#',
                               "system(accent) resolves to a color",
                               __FILE__, __LINE__);
}

XER_UI_TEST(WidgetTree_PointerEventsNoneSkipsHit) {
    using XER::UI::Widgets::Event;
    using XER::UI::Widgets::MouseButton;
    class ClickBox final : public Widget {
    public:
        std::string_view GetStyleTag() const override { return "button"; }
        void Render(XER::UI::Rendering::Renderer&,
                    const XER::UI::Theme::Tokens&) override {}
        void Layout(const XER::UI::Layout::Rect&) override {}
        XER::UI::Layout::Size GetMinSize() const override { return {}; }
        XER::UI::Layout::Size GetPreferredSize() const override { return {}; }
        XER::UI::Layout::Size GetMaxSize() const override { return {}; }
        bool HandleEvent(const XER::UI::Widgets::Event& evt) override {
            if (evt.type == XER::UI::Widgets::Event::Type::Click ||
                evt.type == XER::UI::Widgets::Event::Type::MouseDown) {
                ++hits;
                return true;
            }
            return false;
        }
        int hits = 0;
    };
    auto root = std::make_shared<CssBox>("div");
    auto target = std::make_shared<ClickBox>();
    root->AddChild(target);
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet("button { pointer-events: none; }");
    tree.Layout({0, 0, 100, 40}, XER::UI::Theme::Tokens{});
    target->SetBounds({0, 0, 100, 40});
    root->SetBounds({0, 0, 100, 40});
    Event down;
    down.type = Event::Type::MouseDown;
    down.mouse_button = MouseButton::Left;
    down.position = {10, 10};
    tree.HandleEvent(down);
    XER::UI::Test::ExpectEqual(0, target->hits,
                               "pointer-events:none blocks hit", __FILE__, __LINE__);
    tree.SetStyleSheet("button { pointer-events: auto; }");
    tree.Layout({0, 0, 100, 40}, XER::UI::Theme::Tokens{});
    target->SetBounds({0, 0, 100, 40});
    tree.HandleEvent(down);
    XER::UI::Test::ExpectEqual(1, target->hits,
                               "auto restores hit", __FILE__, __LINE__);
}

XER_UI_TEST(StyleHost_NotPseudoAndNthChild) {
    auto root = std::make_shared<CssBox>("panel");
    auto first = std::make_shared<CssBox>("div");
    auto second = std::make_shared<CssBox>("div");
    auto third = std::make_shared<CssBox>("div");
    first->AddStyleClass("special");
    root->AddChild(first);
    root->AddChild(second);
    root->AddChild(third);

    WidgetStyleHost host;
    host.SetStyleSheet(
        // :not - every button except .special gets the color.
        "div:not(.special) { color: #111111 } "
        // nth-child with the plus form - the tokenizer must not split
        // the functional pseudo at the '+'.
        "div:nth-child(2n+1) { font-size: 30px }");
    host.Update(root);

    XER::UI::Test::ExpectEqual(std::string(""), ValueOf(*first, "color"),
                               ":not excludes .special", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("#111111"),
                               ValueOf(*second, "color"),
                               ":not includes plain", __FILE__, __LINE__);
    // 2n+1 matches children 1 and 3 (1-based).
    XER::UI::Test::ExpectEqual(std::string("30px"),
                               ValueOf(*first, "font-size"),
                               "nth 2n+1 hits first", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string(""),
                               ValueOf(*second, "font-size"),
                               "nth 2n+1 skips second", __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(std::string("30px"),
                               ValueOf(*third, "font-size"),
                               "nth 2n+1 hits third", __FILE__, __LINE__);
}

XER_UI_TEST(WidgetTree_ZIndexReordersHitTesting) {
    using XER::UI::Widgets::Event;
    using XER::UI::Widgets::MouseButton;
    class HitBox final : public Widget {
    public:
        explicit HitBox(const char* tag) : tag_(tag) {}
        std::string_view GetStyleTag() const override { return tag_; }
        void Render(XER::UI::Rendering::Renderer&,
                    const XER::UI::Theme::Tokens&) override {}
        void Layout(const XER::UI::Layout::Rect&) override {}
        XER::UI::Layout::Size GetMinSize() const override { return {}; }
        XER::UI::Layout::Size GetPreferredSize() const override { return {}; }
        XER::UI::Layout::Size GetMaxSize() const override { return {}; }
        bool HandleEvent(const XER::UI::Widgets::Event& evt) override {
            if (evt.type == XER::UI::Widgets::Event::Type::MouseDown) {
                ++hits;
                return true;
            }
            return false;
        }
        std::string tag_;
        int hits = 0;
    };
    auto root = std::make_shared<CssBox>("div");
    auto bottom = std::make_shared<HitBox>("bottom");
    auto top = std::make_shared<HitBox>("top");
    // bottom comes first in document order but wins by z-index.
    root->AddChild(bottom);
    root->AddChild(top);
    WidgetTree tree;
    tree.SetRoot(root);
    tree.SetStyleSheet("bottom { z-index: 5; } top { z-index: 1; }");
    tree.Layout({0, 0, 100, 40}, XER::UI::Theme::Tokens{});
    // Overlapping bounds: both cover the click point.
    root->SetBounds({0, 0, 100, 40});
    bottom->SetBounds({0, 0, 100, 40});
    top->SetBounds({0, 0, 100, 40});
    Event down;
    down.type = Event::Type::MouseDown;
    down.mouse_button = MouseButton::Left;
    down.position = {10, 10};
    tree.HandleEvent(down);
    XER::UI::Test::ExpectEqual(1, bottom->hits,
                               "z-index 5 wins over document order",
                               __FILE__, __LINE__);
    XER::UI::Test::ExpectEqual(0, top->hits,
                               "lower z-index does not receive the hit",
                               __FILE__, __LINE__);
    // Remove the z-index: document order rules again (top wins as the
    // later sibling).
    tree.SetStyleSheet("div { margin: 0px; }");
    tree.Layout({0, 0, 100, 40}, XER::UI::Theme::Tokens{});
    top->SetBounds({0, 0, 100, 40});
    bottom->SetBounds({0, 0, 100, 40});
    tree.HandleEvent(down);
    XER::UI::Test::ExpectEqual(1, top->hits,
                               "document order restored without z-index",
                               __FILE__, __LINE__);
}
