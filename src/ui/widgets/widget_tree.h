#ifndef XER_UI_WIDGETS_WIDGET_TREE_H
#define XER_UI_WIDGETS_WIDGET_TREE_H

#include <unordered_map>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "layout/geometry.h"
#include "theme/tokens.h"
#include "widgets/widget.h"

namespace XER::UI::Theme {
struct Tokens;
}

namespace XER::UI::Rendering {
class Renderer;
}

namespace XER::UI::Core {
class UiEventBus;
}

namespace XER::UI::CSS {
class WidgetStyleHost;
}

namespace XER::UI::Widgets {

// 2x3 affine matrix (a,b,c,d,tx,ty — the Renderer::SetTransform
// layout). One frame's render traversal keeps a stack of these so a
// child's CSS transform composes onto its parent's matrix instead of
// replacing it.
struct RenderTransform {
    float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f;
    float tx = 0.0f, ty = 0.0f;
};

class WidgetTree {
public:
    void SetRoot(std::shared_ptr<Widget> root);
    std::shared_ptr<Widget> GetRoot() const;

    // Overlay layer: a widget rendered above the main tree and hit-tested
    // first. Used by popup-style widgets (Select dropdowns, Dialogs, menus,
    // tooltips). The overlay is laid out to the same bounds as the root.
    void ShowOverlay(std::shared_ptr<Widget> overlay);
    void HideOverlay();
    std::shared_ptr<Widget> GetOverlay() const { return overlay_; }
    void Layout(const Layout::Rect& bounds);
    void Layout(const Layout::Rect& bounds, const Theme::Tokens& tokens);
    // `damage` (optional, client coords): the set of rects that must be
    // repainted. The renderer gets their bounding union via SetFrameDamage
    // and the traversal culls widgets intersecting NONE of the rects;
    // nullptr (or an empty list) means full repaint.
    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens,
                const std::vector<Layout::Rect>* damage = nullptr) const;

    // Diagnostics for the last Render() pass (perf HUD / profiling):
    // `painted` = widgets whose Render() ran, `culled` = widgets skipped
    // entirely by the damage cull. Zeroed at the start of every Render.
    struct FrameWidgetStats {
        std::uint32_t painted = 0;
        std::uint32_t culled = 0;
    };
    FrameWidgetStats LastFrameWidgetStats() const {
        return frame_widget_stats_;
    }
    // Wall time of the last renderer EndFrame() — the canvas->backbuffer
    // blit plus swapchain Present. Everything else inside Render() is
    // widget work; the split tells paint stalls from present stalls.
    double LastEndFrameMs() const { return last_end_frame_ms_; }
    bool HandleEvent(const Event& event);

    // Event bus shared with the owning Window. When set, every incoming
    // event passes through the bus's filter chain (which may mutate or
    // swallow it) and is then published to bus listeners before the tree
    // dispatches it to widgets. Not owned.
    void SetEventBus(Core::UiEventBus* bus) { event_bus_ = bus; }
    Core::UiEventBus* GetEventBus() const { return event_bus_; }

    // Per-frame tick for tree-level animation state (hover tooltips). Widget
    // subtrees are ticked separately by the host via Widget::TickTree.
    void Tick(double dt_seconds);

    // Browser-style requestAnimationFrame, persistent-subscription flavor:
    // every registered callback runs once per Tick BEFORE the tree advances
    // its own animation state, so a callback can invalidate widgets and have
    // the very same frame's paint reflect it (the host flushes dirty state
    // right after Tick). The callback receives the frame delta in seconds —
    // the same dt the CSS transition/keyframes machinery integrates — which
    // keeps app motion wall-clock stable across interval changes.
    //
    // Returns a subscription id for CancelRequestAnimation. Subscribing or
    // cancelling from inside a callback is safe and takes effect on the next
    // frame. A throwing callback is logged through UI diagnostics and skipped
    // for the rest of the frame — sibling callbacks and the tick itself still
    // run, so one bad animation cannot freeze the whole window. Canvas users
    // (ui/canvas, video/canvas) typically subscribe once and Invalidate()
    // their surface from the callback.
    std::uint64_t StartRequestAnimation(
        std::function<void(double dt_seconds)> callback);
    void CancelRequestAnimation(std::uint64_t id);
    std::size_t RequestAnimationCount() const {
        return raf_callbacks_.size();
    }

    // Returns true once if any widget requested a repaint since the previous
    // call, clearing the dirty flags. Used by the host to skip redundant paints.
    bool ConsumeDirtyPaint();
    // Same for layout requests raised through Widget::RequestLayout().
    bool ConsumeLayoutRequest();

    // --- Damage-region tracking (partial repaints) -------------------------
    // Widgets report the bounds they invalidated; the pending list is kept
    // as a small set of rects (NOT one union) so scattered per-tick
    // invalidations (meter + playhead + …) stay scattered instead of
    // merging into near-fullscreen damage. Coordinates are in widget
    // (DIP) space.
    void AddDamageRect(Layout::Rect rect);
    // Cap on pending damage rects. Over the cap, MergeDamageRect folds the
    // new rect into the closest existing one instead of unioning
    // everything into a single rect.
    static constexpr std::size_t kMaxDamageRects = 12;
    // Inserts `rect` into `rects`: merges into an existing rect when they
    // intersect-or-nearly, pushes back while under kMaxDamageRects, else
    // merges into the closest existing rect (smallest union area).
    static void MergeDamageRect(std::vector<Layout::Rect>* rects,
                                const Layout::Rect& rect);
    // Returns the accumulated damage rects and clears them. `valid` is
    // false when nothing was reported — callers should treat that as
    // "repaint all".
    struct DamageRegion {
        std::vector<Layout::Rect> rects;
        bool valid = false;
    };
    DamageRegion ConsumeDamageRect();
    // Structural changes (root/overlay swap) that can affect pixels outside
    // any widget's recorded bounds — forces a full repaint once.
    void RequestFullDamage() { full_damage_pending_ = true; }
    bool ConsumeFullDamage() {
        const bool v = full_damage_pending_;
        full_damage_pending_ = false;
        return v;
    }
    // True while WidgetTree::Layout runs — Invalidate/SetBounds skip
    // damage recording because a layout request already forces a full
    // repaint.
    bool LayoutInProgress() const { return layout_in_progress_; }

    // --- CSS styling (XER::Content::CSS bridge) ----------------------
    // Attaches a WidgetStyleHost mirroring this tree; Update runs
    // automatically at the top of Layout() and Render(), so widget
    // computed styles are always current when they paint or size.
    void SetStyleHost(std::shared_ptr<CSS::WidgetStyleHost> host);
    CSS::WidgetStyleHost* GetStyleHost() const { return style_host_.get(); }
    // Convenience: creates the host on first call and sets/appends a
    // stylesheet parsed from CSS text.
    void SetStyleSheet(std::string_view css_text);
    void AddStyleSheet(std::string_view css_text);
    // Clears the hovered widget (e.g. on WM_MOUSELEAVE).
    void ClearHover();

    // Currently hovered widget (null when the pointer is outside the
    // tree or over dead space). Read by the window cursor logic.
    std::shared_ptr<Widget> HoveredWidget() const {
        return hovered_widget_.lock();
    }
    // Drops left-button mouse capture without a MouseUp (e.g. the OS
    // released capture on focus loss). A synthetic MouseUp is delivered to
    // the captured widget first so drag state (sliders, scrollbars,
    // selections) settles instead of sticking forever.
    void CancelPointerCapture();

    // --- Focus (views::FocusManager contract) -------------------------
    // Moves focus through the tree's focusable set in DFS order, wrapping
    // at both ends (Shift+Tab passes reverse=true). Focus gained here is
    // FocusReason::kTraversal — the focus ring paints. Returns false when
    // nothing is focusable. Tab/Shift+Tab KeyDown events already route
    // through this; hosts call it directly to drive traversal
    // programmatically.
    bool AdvanceFocus(bool reverse);
    // The currently focused widget (nullptr when nothing has focus).
    std::shared_ptr<Widget> GetFocusedWidget() const;
    // Programmatic focus request — FocusReason::kProgrammatic, so the
    // ring paints. Pass nullptr to drop focus entirely.
    void RequestFocus(const std::shared_ptr<Widget>& widget);

    // Fallback handler for right-button MouseDown events that no widget
    // consumed (returns true = handled). Used for context menus.
    void SetContextMenuHandler(std::function<bool(const Event&)> handler) {
        context_menu_handler_ = std::move(handler);
    }

    // Fallback handler for key/text events no focused widget or overlay
    // consumed (returns true = handled). Used for global shortcuts.
    void SetKeyHandler(std::function<bool(const Event&)> handler) {
        key_handler_ = std::move(handler);
    }

private:
    void ClearFocus(const std::shared_ptr<Widget>& widget);
    void ClearPaintDirty(const std::shared_ptr<Widget>& widget);
    void ClearLayoutDirty(const std::shared_ptr<Widget>& widget);
    void UpdateHover(const std::shared_ptr<Widget>& target);
    void HideTooltip();
    void ShowTooltipFor(const std::shared_ptr<Widget>& target);
    void RenderSubtree(
        const std::shared_ptr<Widget>& widget,
        Rendering::Renderer& renderer,
        const Theme::Tokens& tokens,
        const std::vector<Layout::Rect>* cull,
        std::vector<RenderTransform>* transform_stack
    ) const;
    void CollectFocusable(
        const std::shared_ptr<Widget>& widget,
        bool ancestors_available,
        std::vector<std::shared_ptr<Widget>>& widgets
    ) const;
    std::shared_ptr<Widget> FindHitTarget(
        const std::shared_ptr<Widget>& widget,
        const Layout::Point& position,
        bool ancestors_available
    ) const;
    // Click dispatch with parent-chain bubbling (same rule MouseWheel
    // already uses): the event walks from `target` toward the root until
    // a widget consumes it. Shared by the real Click path and the
    // MouseUp-synthesized click so both behave identically.
    bool DispatchClick(
        const std::shared_ptr<Widget>& target,
        const Event& event
    );
    bool MoveFocus(bool backwards);
    void SetFocusedWidget(const std::shared_ptr<Widget>& widget,
                          FocusReason reason);
    // Deepest widget (DFS) carrying the focused_ flag anywhere in the
    // subtree — including non-focusable/disabled widgets that were
    // focused before they became ineligible.
    std::shared_ptr<Widget> FindFocused(
        const std::shared_ptr<Widget>& widget) const;

    // requestAnimationFrame subscriptions: id -> callback. Iterated by
    // copy inside Tick so callbacks may subscribe/cancel reentrantly.
    std::unordered_map<std::uint64_t, std::function<void(double)>>
        raf_callbacks_;
    std::uint64_t next_raf_id_ = 1;

    std::shared_ptr<Widget> root_;
    std::shared_ptr<Widget> overlay_;
    std::weak_ptr<Widget> focus_restore_;  // invoker to refocus on overlay close
    // Passive layer (tooltips): rendered above the root but never
    // hit-tested, so it can't steal input from the widget underneath.
    std::shared_ptr<Widget> passive_overlay_;
    std::weak_ptr<Widget> tooltip_target_;
    double hover_time_ = 0.0;
    bool tooltip_shown_ = false;
    double tooltip_warm_clock_ = 10.0;  // seconds since last tooltip shown
    Layout::Point dwell_position_{};    // cursor anchor for stop-detection
    Layout::Rect last_bounds_;
    // Last tokens passed to Layout(bounds, tokens); reused when overlays
    // and tooltips are shown between relayouts.
    Theme::Tokens last_tokens_{};
    Layout::Point last_pointer_position_{};
    std::weak_ptr<Widget> left_mouse_down_target_;
    std::weak_ptr<Widget> synthesized_click_target_;
    std::weak_ptr<Widget> hovered_widget_;
    Layout::Point synthesized_click_position_;
    bool suppress_duplicate_click_ = false;
    // Invalidated widget bounds since the last ConsumeDamageRect — kept
    // as a capped list of disjoint-ish rects (see MergeDamageRect).
    std::vector<Layout::Rect> pending_damage_;
    bool full_damage_pending_ = false;
    bool layout_in_progress_ = false;
    std::function<bool(const Event&)> context_menu_handler_;
    std::function<bool(const Event&)> key_handler_;
    Core::UiEventBus* event_bus_ = nullptr;
    // CSS opacity transitions: the painted opacity per widget chases
    // its computed target across frames; mutable because Render() is
    // const while interpolation is internal frame state.
    struct OpacityTransition {
        float start = 1.0f;
        float target = 1.0f;
        float elapsed = 0.0f;
        float current = 1.0f;
    };
    struct FillTransition {
        Theme::Color start{};
        Theme::Color target{};
        float elapsed = 0.0f;
        Theme::Color current{};
    };
    mutable std::unordered_map<const Widget*, OpacityTransition>
        transition_opacity_;
    mutable std::unordered_map<const Widget*, FillTransition>
        transition_fill_;

    // CSS transform transitions: the affine components (a/d scale,
    // tx/ty translation) interpolate numerically — enough for the
    // translate/scale fragment grammar ParseStyleTransform supports.
    struct TransformTransition {
        RenderTransform start{};
        RenderTransform target{};
        float elapsed = 0.0f;
        RenderTransform current{};
    };
    mutable std::unordered_map<const Widget*, TransformTransition>
        transition_transform_;
    mutable std::unordered_map<const Widget*, FillTransition>
        transition_border_;

    // @keyframes animation clocks per widget (elapsed seconds since
    // binding first painted). Entries erase when a finite animation
    // completes; infinite ones persist while the binding remains.
    mutable std::unordered_map<const Widget*, float> keyframe_clocks_;
    double last_tick_dt_ = 0.0;
    // mutable: Render() is const but style resolution is internal
    // bookkeeping — it writes ComputedStyle onto widgets.
    mutable std::shared_ptr<CSS::WidgetStyleHost> style_host_;
    // mutable for the same reason: Render() is const but per-frame
    // counters are bookkeeping, reset at the top of every Render().
    mutable FrameWidgetStats frame_widget_stats_;
    mutable double last_end_frame_ms_ = 0.0;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_WIDGET_TREE_H
