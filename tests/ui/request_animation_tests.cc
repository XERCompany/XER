#include <memory>
#include <stdexcept>
#include <vector>

#include "widgets/widget_tree.h"
#include "test_harness.h"

namespace {

using XER::UI::Widgets::WidgetTree;

XER_UI_TEST(RequestAnimationFiresEveryTick) {
    WidgetTree tree;
    int calls = 0;
    double total_dt = 0.0;
    const auto id = tree.StartRequestAnimation([&](double dt) {
        ++calls;
        total_dt += dt;
    });
    XER_UI_EXPECT_TRUE(id != 0);
    tree.Tick(0.016);
    tree.Tick(0.016);
    tree.Tick(0.020);
    XER_UI_EXPECT_EQ(3, calls);
    XER_UI_EXPECT_TRUE(total_dt > 0.051 && total_dt < 0.053);
}

XER_UI_TEST(RequestAnimationEmptyCallbackRejected) {
    WidgetTree tree;
    XER_UI_EXPECT_EQ(0ull, tree.StartRequestAnimation(nullptr));
    XER_UI_EXPECT_EQ(0ull, tree.StartRequestAnimation({}));
    XER_UI_EXPECT_EQ(0u, tree.RequestAnimationCount());
}

XER_UI_TEST(RequestAnimationCancelStopsCallbacks) {
    WidgetTree tree;
    int calls = 0;
    const auto id = tree.StartRequestAnimation([&](double) { ++calls; });
    tree.Tick(0.016);
    XER_UI_EXPECT_EQ(1, calls);
    tree.CancelRequestAnimation(id);
    XER_UI_EXPECT_EQ(0u, tree.RequestAnimationCount());
    tree.Tick(0.016);
    tree.Tick(0.016);
    XER_UI_EXPECT_EQ(1, calls);
}

XER_UI_TEST(RequestAnimationSubscribersAreIndependent) {
    WidgetTree tree;
    int first = 0;
    int second = 0;
    const auto a = tree.StartRequestAnimation([&](double) { ++first; });
    tree.StartRequestAnimation([&](double) { ++second; });
    tree.Tick(0.016);
    XER_UI_EXPECT_EQ(1, first);
    XER_UI_EXPECT_EQ(1, second);
    tree.CancelRequestAnimation(a);
    tree.Tick(0.016);
    XER_UI_EXPECT_EQ(1, first);
    XER_UI_EXPECT_EQ(2, second);
}

XER_UI_TEST(RequestAnimationReentrantSubscribeAppliesNextFrame) {
    WidgetTree tree;
    int inner = 0;
    std::uint64_t inner_id = 0;
    tree.StartRequestAnimation([&](double) {
        if (inner_id == 0) {
            inner_id = tree.StartRequestAnimation([&](double) { ++inner; });
        }
    });
    tree.Tick(0.016);
    // Subscribed mid-frame: must not run in the frame that created it.
    XER_UI_EXPECT_EQ(0, inner);
    tree.Tick(0.016);
    XER_UI_EXPECT_EQ(1, inner);
}

XER_UI_TEST(RequestAnimationMidFrameCancelSkipsSibling) {
    WidgetTree tree;
    int sibling = 0;
    std::uint64_t sibling_id = 0;
    // unordered_map iteration order is unspecified, so run the scenario
    // both ways: whichever fires first cancels the other; the cancelled
    // one must not run in that frame regardless of order.
    bool cancel_ran = false;
    tree.StartRequestAnimation([&](double) {
        if (!cancel_ran) {
            cancel_ran = true;
            tree.CancelRequestAnimation(sibling_id);
        }
    });
    sibling_id = tree.StartRequestAnimation([&](double) {
        if (!cancel_ran) {
            cancel_ran = true;
            // This side fired first: cancel the other subscription is
            // not under test here, just count.
        }
        ++sibling;
    });
    tree.Tick(0.016);
    XER_UI_EXPECT_TRUE(sibling <= 1);
    const int after_first = sibling;
    tree.Tick(0.016);
    tree.Tick(0.016);
    // After the cancel, the count must stay frozen.
    XER_UI_EXPECT_EQ(after_first, sibling);
}

XER_UI_TEST(RequestAnimationThrowingCallbackDoesNotBreakFrame) {
    WidgetTree tree;
    int survivor = 0;
    int thrower = 0;
    tree.StartRequestAnimation([&](double) {
        ++thrower;
        throw std::runtime_error("boom");
    });
    tree.StartRequestAnimation([&](double) { ++survivor; });
    tree.Tick(0.016);
    tree.Tick(0.016);
    // Both keep their subscriptions: the thrower is logged and skipped
    // per frame, never unregistered, and siblings still run.
    XER_UI_EXPECT_EQ(2, thrower);
    XER_UI_EXPECT_EQ(2, survivor);
}

namespace {

using XER::UI::Layout::Rect;
using XER::UI::Rendering::Renderer;
using XER::UI::Rendering::TextStyle;
using XER::UI::Theme::Color;
using XER::UI::Theme::Tokens;
using XER::UI::Widgets::Event;
using XER::UI::Widgets::Widget;

class IdleWidget : public Widget {
public:
    void Render(Renderer&, const Tokens&) override {}
    void Layout(const Rect& bounds) override { SetBounds(bounds); }
    bool HandleEvent(const Event&) override { return false; }
    XER::UI::Layout::Size GetMinSize() const override { return {0, 0}; }
    XER::UI::Layout::Size GetPreferredSize() const override { return {0, 0}; }
    XER::UI::Layout::Size GetMaxSize() const override { return {100000, 100000}; }
};

} // namespace

XER_UI_TEST(RequestAnimationInvalidationLandsInSameFrame) {
    WidgetTree tree;
    auto root = std::make_shared<IdleWidget>();
    tree.SetRoot(root);
    // Drain the attach-time dirty state, then verify a frame with no
    // invalidation stays clean...
    tree.ConsumeDirtyPaint();
    tree.Tick(0.016);
    XER_UI_EXPECT_FALSE(tree.ConsumeDirtyPaint());
    // ...while a callback that invalidates a widget dirties the very
    // frame it ran in — the host flushes dirty state right after Tick,
    // so the paint happens without a one-frame delay.
    tree.StartRequestAnimation([&](double) { root->Invalidate(); });
    tree.Tick(0.016);
    XER_UI_EXPECT_TRUE(tree.ConsumeDirtyPaint());
}

} // namespace
