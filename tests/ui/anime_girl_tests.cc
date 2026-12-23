#include <cmath>
#include <memory>
#include <vector>

#include "rendering/renderer.h"
#include "widgets/anime_girl.h"
#include "widgets/widget_tree.h"
#include "test_harness.h"

namespace {

using XER::UI::Layout::Rect;
using XER::UI::Theme::Color;
using XER::UI::Theme::Tokens;
using XER::UI::Widgets::AnimeGirl;
using XER::UI::Widgets::WidgetTree;

// Records every filled shape; animations become visible as geometry deltas.
class RecordingRenderer final : public XER::UI::Rendering::Renderer {
public:
    struct Fill {
        Rect rect;
        Color color;
    };
    std::vector<Fill> fills;

    void BeginFrame(Rect) override { fills.clear(); }
    void EndFrame() override {}
    void FillRect(Rect rect, Color color, float) override { fills.push_back({rect, color}); }
    void StrokeRect(Rect, Color, float, float) override {}
    void DrawLine(XER::UI::Layout::Point, XER::UI::Layout::Point, Color, float) override {}
    void DrawText(std::string_view, Rect, XER::UI::Rendering::TextStyle) override {}
    XER::UI::Layout::Size MeasureText(std::string_view, XER::UI::Rendering::TextStyle) const override {
        return {};
    }
};

Tokens TestTokens() {
    Tokens tokens;
    return tokens;
}

// Renders one frame after advancing time by dt; returns the fills.
std::vector<RecordingRenderer::Fill> Frame(WidgetTree& tree, RecordingRenderer& renderer,
                                           const Tokens& tokens, double dt) {
    tree.Tick(dt);
    tree.Render(renderer, tokens);
    return renderer.fills;
}

XER_UI_TEST(AnimeGirlSubscribesAnimationOnFirstRender) {
    WidgetTree tree;
    auto girl = AnimeGirl::Create();
    tree.SetRoot(girl);
    girl->Layout(Rect{0, 0, 200, 280});
    XER_UI_EXPECT_EQ(0u, tree.RequestAnimationCount());
    RecordingRenderer renderer;
    const Tokens tokens = TestTokens();
    tree.Render(renderer, tokens);
    XER_UI_EXPECT_EQ(1u, tree.RequestAnimationCount());
    XER_UI_EXPECT_TRUE(!renderer.fills.empty());
}

XER_UI_TEST(AnimeGirlBreathingMovesGeometry) {
    WidgetTree tree;
    auto girl = AnimeGirl::Create();
    tree.SetRoot(girl);
    girl->Layout(Rect{0, 0, 200, 280});
    RecordingRenderer renderer;
    const Tokens tokens = TestTokens();
    const auto first = Frame(tree, renderer, tokens, 0.016);
    // Breathing period is 3.8s: a quarter period apart the bob reverses.
    const auto later = Frame(tree, renderer, tokens, 0.95);
    XER_UI_EXPECT_EQ(first.size(), later.size());
    bool moved = false;
    for (size_t i = 0; i < first.size() && !moved; ++i)
        moved = std::abs(first[i].rect.y - later[i].rect.y) > 0.5f;
    XER_UI_EXPECT_TRUE(moved);
}

XER_UI_TEST(AnimeGirlBlinksWithinFourSeconds) {
    WidgetTree tree;
    auto girl = AnimeGirl::Create();
    tree.SetRoot(girl);
    girl->Layout(Rect{0, 0, 200, 280});
    RecordingRenderer renderer;
    const Tokens tokens = TestTokens();
    Frame(tree, renderer, tokens, 0.016);
    // The eye lash slides downward as the eye closes: track its y across
    // frames — at some point inside four seconds the blink must appear as a
    // downward jump of a dark fill in the eye band (y roughly 100-120 at this
    // widget size).
    bool blinked = false;
    float baseline = -1.0f;
    for (int i = 0; i < 250 && !blinked; ++i) {
        const auto fills = Frame(tree, renderer, tokens, 0.016);
        for (const auto& fill : fills) {
            // The lash color is a dark scaled hair color inside the eye band.
            if (fill.color.r < 0.35f && fill.color.b < 0.45f &&
                fill.rect.y > 95.0f && fill.rect.y < 135.0f &&
                fill.rect.height < 8.0f && fill.rect.width > 18.0f) {
                if (baseline < 0.0f) baseline = fill.rect.y;
                else if (fill.rect.y - baseline > 6.0f) blinked = true;
            }
        }
    }
    XER_UI_EXPECT_TRUE(blinked);
}

XER_UI_TEST(AnimeGirlPupilsFollowCursor) {
    WidgetTree tree;
    auto girl = AnimeGirl::Create();
    tree.SetRoot(girl);
    girl->Layout(Rect{0, 0, 200, 280});
    RecordingRenderer renderer;
    const Tokens tokens = TestTokens();
    Frame(tree, renderer, tokens, 0.016);
    // Far-left cursor versus far-right cursor must shift the iris group.
    XER::UI::Widgets::Event move;
    move.type = XER::UI::Widgets::Event::Type::MouseMove;
    move.position = {0.0f, 140.0f};
    girl->HandleEvent(move);
    for (int i = 0; i < 30; ++i) Frame(tree, renderer, tokens, 0.016);
    const auto left = renderer.fills;
    move.position = {200.0f, 140.0f};
    girl->HandleEvent(move);
    for (int i = 0; i < 30; ++i) Frame(tree, renderer, tokens, 0.016);
    const auto right = renderer.fills;
    XER_UI_EXPECT_EQ(left.size(), right.size());
    bool shifted = false;
    for (size_t i = 0; i < left.size() && !shifted; ++i)
        shifted = std::abs(left[i].rect.x - right[i].rect.x) > 0.5f;
    XER_UI_EXPECT_TRUE(shifted);
}

XER_UI_TEST(AnimeGirlTalkingOpensMouth) {
    WidgetTree tree;
    auto girl = AnimeGirl::Create();
    tree.SetRoot(girl);
    girl->Layout(Rect{0, 0, 200, 280});
    RecordingRenderer renderer;
    const Tokens tokens = TestTokens();
    Frame(tree, renderer, tokens, 0.016);
    float closed_height = 0.0f;
    for (const auto& fill : renderer.fills) {
        if (fill.color.r > 0.6f && fill.color.g < 0.5f && fill.color.b < 0.55f &&
            fill.rect.y > 140.0f && fill.rect.y < 160.0f && fill.rect.height < 6.0f)
            closed_height = fill.rect.height;
    }
    XER_UI_EXPECT_TRUE(closed_height > 0.0f);
    girl->SetTalking(true);
    float max_height = 0.0f;
    for (int i = 0; i < 60; ++i) {
        Frame(tree, renderer, tokens, 0.05);
        for (const auto& fill : renderer.fills) {
            if (fill.color.r > 0.6f && fill.color.g < 0.5f && fill.color.b < 0.55f &&
                fill.rect.y > 140.0f && fill.rect.y < 165.0f)
                max_height = std::max(max_height, fill.rect.height);
        }
    }
    XER_UI_EXPECT_TRUE(max_height > closed_height + 2.0f);
}

XER_UI_TEST(AnimeGirlDestructorCancelsSubscription) {
    WidgetTree tree;
    {
        auto girl = AnimeGirl::Create();
        tree.SetRoot(girl);
        girl->Layout(Rect{0, 0, 200, 280});
        RecordingRenderer renderer;
        const Tokens tokens = TestTokens();
        tree.Render(renderer, tokens);
        XER_UI_EXPECT_EQ(1u, tree.RequestAnimationCount());
        tree.SetRoot(nullptr);
    }
    XER_UI_EXPECT_EQ(0u, tree.RequestAnimationCount());
    // Ticking after destruction must not crash — the callback is gone.
    tree.Tick(0.016);
}

}  // namespace
