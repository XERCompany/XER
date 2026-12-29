#include "widget_tree.h"

#ifdef _WIN32
// Before renderer.h so its macro hygiene (#undef DrawText) applies.
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <chrono>
#include <format>
#include <iterator>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>

#include "../debug/debug_internal.h"
#include "core/ui_events.h"
#include "core/ui_log.h"
#include "rendering/renderer.h"
#include "style/widget_style_host.h"
#include "theme/tokens.h"
#include "widgets/tooltip.h"
#include "style/style_values.h"

namespace {

// CSS cubic-bezier timing: solve x(t) = progress for the curve with
// control points (x1,y1,x2,y2) by Newton iteration with a bisection
// fallback - the standard web-platform approach, monotonic in x by
// spec constraint 0 <= x1,x2 <= 1.
inline float CubicBezierEase(float x1, float y1, float x2, float y2,
                             float p) {
    if (p <= 0.0f) return 0.0f;
    if (p >= 1.0f) return 1.0f;
    auto sample_x = [&](float t) {
        const float u = 1.0f - t;
        return 3.0f * u * u * t * x1 + 3.0f * u * t * t * x2 +
               t * t * t;
    };
    auto sample_y = [&](float t) {
        const float u = 1.0f - t;
        return 3.0f * u * u * t * y1 + 3.0f * u * t * t * y2 +
               t * t * t;
    };
    auto sample_dx = [&](float t) {
        const float u = 1.0f - t;
        return 3.0f * u * u * x1 + 6.0f * u * t * (x2 - x1) +
               3.0f * t * t * (1.0f - x2);
    };
    float t = p;
    for (int i = 0; i < 8; ++i) {
        const float err = sample_x(t) - p;
        if (std::fabs(err) < 1e-5f) break;
        const float d = sample_dx(t);
        if (std::fabs(d) < 1e-5f) break;
        t -= err / d;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
    }
    // Bisection fallback when Newton stalls (flat derivatives).
    if (std::fabs(sample_x(t) - p) > 1e-4f) {
        float lo = 0.0f, hi = 1.0f;
        t = p;
        for (int i = 0; i < 32; ++i) {
            const float x = sample_x(t);
            if (std::fabs(x - p) < 1e-5f) break;
            if (x < p) lo = t; else hi = t;
            t = (lo + hi) * 0.5f;
        }
    }
    return sample_y(t);
}

// One funnel for the transition easing decision: linear fast path,
// steps() quantization, cubic-bezier custom curves, and the smoothstep
// fallback for the 'ease' preset.
template <typename CssT>
inline float EvalTransitionEase(const CssT& css, float p) {
    if (css.transition_ease == 0) return p;
    if (css.transition_ease == 3) {
        // steps(): quantize progress into n jumps. jump-end holds each
        // value until the step completes; jump-start leaps immediately;
        // jump-none/both drop end/start values per spec.
        const float n = static_cast<float>(css.steps_count);
        float q = 0.0f;
        switch (css.steps_jump) {
            case 1:  q = std::floor(p * n) / n + 1.0f / n; break;
            case 2:  q = std::floor(p * n) / (n - 1.0f); break;
            case 3:  q = std::floor(p * n) / (n - 1.0f); break;
            default: q = std::floor(p * n) / n; break;
        }
        return std::clamp(q, 0.0f, 1.0f);
    }
    if (css.transition_ease == 2) {
        return CubicBezierEase(css.bezier[0], css.bezier[1],
                               css.bezier[2], css.bezier[3], p);
    }
    if (css.transition_ease == 4) {
        // XER spring(): step response of a unit-mass damped harmonic
        // oscillator. Time is progress scaled by the transition
        // duration so the physics track the authored timeline; the
        // value overshoots 1.0 on underdamped springs (the signature
        // bounce) and the caller's clamp handles channel bounds.
        const float dur = css.transition_duration.value_or(0.3f);
        const float time = p * dur;
        const float k = css.spring_stiffness;
        const float c = css.spring_damping;
        const float w = std::sqrt(k);           // natural frequency
        const float zeta = c / (2.0f * w);      // damping ratio
        float x;
        if (zeta < 1.0f) {
            const float wd = w * std::sqrt(1.0f - zeta * zeta);
            const float env = std::exp(-zeta * w * time);
            x = 1.0f - env * (std::cos(wd * time) +
                              (zeta * w / wd) * std::sin(wd * time));
        } else {
            // critically/over damped: no overshoot, exponential settle.
            x = 1.0f - std::exp(-w * time) * (1.0f + w * time);
        }
        return x;
    }
    return p * p * (3.0f - 2.0f * p);
}

// XER hue rotation: RGB -> HSL, rotate, -> RGB. H in degrees 0-360.
inline void RgbToHsl(float r, float g, float b,
                     float* h, float* s, float* l) {
    const float mx = std::max({r, g, b});
    const float mn = std::min({r, g, b});
    const float d = mx - mn;
    *l = (mx + mn) * 0.5f;
    if (d <= 0.0f) {
        *h = 0.0f;
        *s = 0.0f;
        return;
    }
    *s = d / (1.0f - std::fabs(2.0f * *l - 1.0f) + 1e-6f);
    if (mx == r) *h = 60.0f * std::fmod((g - b) / d, 6.0f);
    else if (mx == g) *h = 60.0f * ((b - r) / d + 2.0f);
    else *h = 60.0f * ((r - g) / d + 4.0f);
    if (*h < 0.0f) *h += 360.0f;
}

inline void HslToRgb(float h, float s, float l,
                     float* r, float* g, float* b) {
    h = std::fmod(h, 360.0f);
    if (h < 0.0f) h += 360.0f;
    const float c = (1.0f - std::fabs(2.0f * l - 1.0f)) * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f));
    const float m = l - c * 0.5f;
    float rr = 0, gg = 0, bb = 0;
    if (h < 60.0f)       { rr = c; gg = x; }
    else if (h < 120.0f) { rr = x; gg = c; }
    else if (h < 180.0f) { gg = c; bb = x; }
    else if (h < 240.0f) { gg = x; bb = c; }
    else if (h < 300.0f) { rr = x; bb = c; }
    else                 { rr = c; bb = x; }
    *r = rr + m;
    *g = gg + m;
    *b = bb + m;
}

// Accessibility: prefers-reduced-motion derives from the OS setting
// (Windows: SPI_GETCLIENTAREAANIMATION) with an env-var override for
// testing and remote sessions.
inline bool SystemPrefersReducedMotion() {
    if (const char* v = std::getenv("XER_REDUCED_MOTION")) {
        return v[0] == '1';
    }
#ifdef _WIN32
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) {
        return enabled == FALSE;
    }
#endif
    return false;
}

}  // namespace


namespace XER::UI::Widgets {
namespace {

// Reads a computed-style float (opacity etc.); returns fallback when
// the property is absent or unparsable.
float StyleFloat(const Widget& w, std::string_view prop,
                 float fallback) {
    const std::string* v = w.StyleValue(prop);
    if (v == nullptr) {
        return fallback;
    }
    try {
        return std::stof(*v);
    } catch (...) {
        return fallback;
    }
}

// Parses `translate(x,y)` / `scale(x[,y])` fragments from the CSS
// `transform` value into `out` — enough for element offsets/zooms
// carried into the render worker. Returns true when a transform was
// specified.
bool ParseStyleTransform(const Widget& w, RenderTransform* out) {
    const std::string* v = w.StyleValue("transform");
    if (v == nullptr || v->empty() || *v == "none") {
        return false;
    }
    bool any = false;
    auto args = [&](std::string_view fn, std::vector<float>* parsed) {
        const auto open = v->find(std::string(fn) + "(");
        if (open == std::string::npos) {
            return;
        }
        const auto close = v->find(')', open);
        const std::string body =
            v->substr(open + fn.size() + 1, close - open - fn.size() - 1);
        for (const auto& part : std::views::split(body, ',')) {
            try {
                parsed->push_back(
                    std::stof(std::string(part.begin(), part.end())));
            } catch (...) {
            }
        }
    };
    std::vector<float> t, s, r;
    args("translate", &t);
    args("scale", &s);
    args("rotate", &r);
    if (t.size() >= 2) {
        out->tx = t[0];
        out->ty = t[1];
        any = true;
    }
    if (!s.empty()) {
        out->a = s[0];
        out->d = s.size() > 1 ? s[1] : s[0];
        any = true;
    }
    if (!r.empty()) {
        // rotate(deg): CSS angles are degrees; compose as a pure
        // rotation — combined with scale the affine stays exact since
        // ComposeTransform multiplies full matrices downstream.
        constexpr float kPi = 3.14159265358979323846f;
        const float rad = r[0] * kPi / 180.0f;
        const float cs = std::cos(rad);
        const float sn = std::sin(rad);
        const float a = out->a, b = out->b, c = out->c, d = out->d;
        out->a = a * cs - b * sn;
        out->b = a * sn + b * cs;
        out->c = c * cs - d * sn;
        out->d = c * sn + d * cs;
        any = true;
    }
    return any;
}

// parent ∘ child — applies `child` first, then `parent`: the child's
// transform is expressed in the parent's coordinate space, so nested
// transformed elements accumulate instead of clobbering each other.
RenderTransform ComposeTransform(const RenderTransform& parent,
                                 const RenderTransform& child) {
    return {parent.a * child.a + parent.c * child.b,
            parent.b * child.a + parent.d * child.b,
            parent.a * child.c + parent.c * child.d,
            parent.b * child.c + parent.d * child.d,
            parent.a * child.tx + parent.c * child.ty + parent.tx,
            parent.b * child.tx + parent.d * child.ty + parent.ty};
}

// RAII unwinder for one element's renderer state — on ANY exit path
// (including exceptions from widget->Render or a child's subtree) it
// pops clip → transform → layer in reverse push order, restoring the
// parent's transform matrix so the remote worker's stacks stay
// balanced.
struct ElementScope {
    Rendering::Renderer& renderer;
    std::vector<RenderTransform>* stack;
    bool clipped = false;
    bool transformed = false;
    bool layered = false;
    ElementScope(Rendering::Renderer& r,
                 std::vector<RenderTransform>* s)
        : renderer(r), stack(s) {}
    ElementScope(const ElementScope&) = delete;
    ElementScope& operator=(const ElementScope&) = delete;
    ~ElementScope() {
        if (clipped) {
            renderer.PopClip();
        }
        if (transformed) {
            stack->pop_back();
            if (stack->empty()) {
                renderer.ResetTransform();
            } else {
                const RenderTransform& m = stack->back();
                renderer.SetTransform(m.a, m.b, m.c, m.d, m.tx, m.ty);
            }
        }
        if (layered) {
            renderer.PopLayer();
        }
    }
};

}  // namespace

void WidgetTree::SetRoot(std::shared_ptr<Widget> root) {
    ClearFocus(root_);
    HideTooltip();
    // UpdateHover(nullptr) also clears hovered_=false on the old widget;
    // a bare weak_ptr reset would leave it stuck in the hover state.
    UpdateHover(nullptr);
    root_ = std::move(root);
    RequestFullDamage();
    if (root_ != nullptr) {
        root_->SetTreeRecursive(this);
    }
}

void WidgetTree::ShowOverlay(std::shared_ptr<Widget> overlay) {
    HideTooltip();
    ClearFocus(overlay_);
    // APG dialog pattern: remember who had focus so it can be restored
    // when the overlay closes — keyboard users must land back on the
    // invoking element, not lose their place in the tab order.
    focus_restore_ = FindFocused(root_);
    // Modal layer: drop stale hover state on the main tree so no widget
    // keeps a hover highlight while it is unreachable.
    UpdateHover(nullptr);
    overlay_ = std::move(overlay);
    RequestFullDamage();
    if (overlay_ != nullptr) {
        overlay_->SetTreeRecursive(this);
        overlay_->SetBounds(last_bounds_);
        overlay_->Layout(last_bounds_, last_tokens_);
        // Move focus into the overlay so keyboard input (Escape etc.) works.
        // Prefer focusable descendants; fall back to the overlay root itself.
        std::vector<std::shared_ptr<Widget>> focusable;
        for (const auto& child : overlay_->GetChildren()) {
            CollectFocusable(child, true, focusable);
        }
        if (focusable.empty()) {
            CollectFocusable(overlay_, true, focusable);
        }
        if (!focusable.empty()) {
            SetFocusedWidget(focusable.front(), FocusReason::kProgrammatic);
        }
    }
}

void WidgetTree::HideOverlay() {
    ClearFocus(overlay_);
    UpdateHover(nullptr);
    overlay_.reset();
    // Focus returns to the invoker when it still exists and is visible;
    // otherwise leave focus unset — forcing it onto an arbitrary widget
    // is worse than letting the next Tab start the order fresh.
    if (auto restore = focus_restore_.lock()) {
        if (restore->IsEffectivelyVisible() && restore->IsEnabled()) {
            SetFocusedWidget(restore, FocusReason::kProgrammatic);
        }
    }
    focus_restore_.reset();
    RequestFullDamage();
}

std::shared_ptr<Widget> WidgetTree::GetRoot() const {
    return root_;
}

void WidgetTree::Layout(const Layout::Rect& bounds) {
    Layout(bounds, last_tokens_);
}

void WidgetTree::SetStyleHost(
    std::shared_ptr<CSS::WidgetStyleHost> host) {
    style_host_ = std::move(host);
    // Styles can change sizes — relayout + repaint.
    if (root_) root_->RequestLayout();
    RequestFullDamage();
}

void WidgetTree::SetStyleSheet(std::string_view css_text) {
    if (!style_host_)
        style_host_ = std::make_shared<CSS::WidgetStyleHost>();
    style_host_->SetStyleSheet(css_text);
    if (root_) root_->RequestLayout();
    RequestFullDamage();
}

void WidgetTree::AddStyleSheet(std::string_view css_text) {
    if (!style_host_)
        style_host_ = std::make_shared<CSS::WidgetStyleHost>();
    style_host_->AddStyleSheet(css_text);
    if (root_) root_->RequestLayout();
    RequestFullDamage();
}

void WidgetTree::Layout(const Layout::Rect& bounds, const Theme::Tokens& tokens) {
    // The shadcn user-agent identity is the toolkit default: the host
    // exists even when the application never writes a line of CSS.
    if (!style_host_)
        style_host_ = std::make_shared<CSS::WidgetStyleHost>();
    if (style_host_) {
        // @media environment follows the real viewport every layout:
        // crossing a min-width/max-width boundary recompiles the
        // RuleSet inside the host. Dark derives from the theme
        // background luminance so prefers-color-scheme tracks the
        // active palette without app wiring.
        const float lum = 0.2126f * tokens.background.r +
                          0.7152f * tokens.background.g +
                          0.0722f * tokens.background.b;
        style_host_->SetMediaEnvironment(bounds.width, bounds.height,
                                         lum < 0.5f,
                                         SystemPrefersReducedMotion());
        style_host_->Update(root_);
    }
    last_bounds_ = bounds;
    last_tokens_ = tokens;
    layout_in_progress_ = true;
    if (root_ != nullptr) {
        root_->SetBounds(bounds);
        root_->Layout(bounds, tokens);
    }
    if (overlay_ != nullptr) {
        overlay_->SetBounds(bounds);
        overlay_->Layout(bounds, tokens);
    }
    if (passive_overlay_ != nullptr) {
        passive_overlay_->SetBounds(bounds);
        passive_overlay_->Layout(bounds, tokens);
    }
    layout_in_progress_ = false;
}

void WidgetTree::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens,
                        const std::vector<Layout::Rect>* damage) const {
    frame_widget_stats_ = {};
    if (style_host_) style_host_->Update(root_);
    if (root_ == nullptr || !root_->IsVisible()) {
        return;
    }

    const Layout::Rect bounds = root_->GetBounds();
    // Clip = bounding union of the damage rects (or full bounds). The
    // present path and the canvas clip still take a single rect; only the
    // traversal cull below uses the individual rects. A 1px margin keeps
    // anti-aliased edges at the damage boundary from being shaved by the
    // aliased clip.
    Layout::Rect clip = bounds;
    if (damage != nullptr && !damage->empty()) {
        clip = damage->front();
        for (const Layout::Rect& r : *damage) {
            clip = clip.Union(r);
        }
    }
    clip.x -= 1.0f;
    clip.y -= 1.0f;
    clip.width += 2.0f;
    clip.height += 2.0f;

    renderer.SetFrameDamage(clip);
    renderer.BeginFrame(bounds);
    // A freshly recreated canvas has no retained pixels: ignoring the
    // damage clip for this one frame prevents clear-color voids.
    const bool fresh_targets = renderer.TakeTargetsRecreated();
    const bool clipped_passes =
        !fresh_targets && damage != nullptr && !damage->empty();
    // Render once per damage rect, clipped to exactly that rect. A
    // single union clip would let an ancestor's background fill wipe
    // culled children sitting inside the union but outside every real
    // damage rect — permanent holes in the retained canvas (verified
    // 2026-11-22: ProjectManagerScreen's FillRect erased the Create
    // Project button whenever a diagonal union spanned it).
    static const bool no_cull = [] {
        const char* v = std::getenv("XER_UI_NOCULL");
        return v != nullptr && v[0] == '1';
    }();
    const std::size_t pass_count =
        (clipped_passes && !no_cull) ? damage->size() : 1;
    for (std::size_t pass = 0; pass < pass_count; ++pass) {
        Layout::Rect pass_clip = bounds;
        std::vector<Layout::Rect> pass_cull;
        if (clipped_passes && !no_cull) {
            pass_clip = (*damage)[pass];
            // 1px margin keeps anti-aliased edges at the damage
            // boundary from being shaved by the aliased clip.
            pass_clip.x -= 1.0f;
            pass_clip.y -= 1.0f;
            pass_clip.width += 2.0f;
            pass_clip.height += 2.0f;
            pass_cull.push_back(pass_clip);
        }
        renderer.PushClip(pass_clip);
        // Transform stack per pass: each element's CSS transform
        // composes onto its parent's matrix; scope guards pop exactly
        // what they push.
        std::vector<RenderTransform> transform_stack;
        const std::vector<Layout::Rect>* cull =
            pass_cull.empty() ? nullptr : &pass_cull;
        try {
            RenderSubtree(root_, renderer, tokens, cull,
                          &transform_stack);
            if (overlay_ != nullptr) {
                RenderSubtree(overlay_, renderer, tokens, cull,
                              &transform_stack);
            }
            if (passive_overlay_ != nullptr) {
                RenderSubtree(passive_overlay_, renderer, tokens, cull,
                              &transform_stack);
            }
        } catch (...) {
            // Balance the pass clip before the throw escapes — an
            // unbalanced PushClip would clip every later frame.
            renderer.PopClip();
            throw;
        }
        renderer.PopClip();
    }
    const auto end_frame_start = std::chrono::steady_clock::now();
    renderer.EndFrame();
    last_end_frame_ms_ = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - end_frame_start).count();
}

bool WidgetTree::HandleEvent(const Event& event) {
    if (root_ == nullptr) {
        return false;
    }
    Event filtered_event = event;
    if (event_bus_ != nullptr && !event_bus_->Dispatch(filtered_event)) {
        // A filter swallowed the event; it counts as handled.
        return true;
    }
    const Event& evt = filtered_event;
    // Presses, wheel and keys dismiss a visible tooltip immediately.
    if (evt.type == Event::Type::MouseDown ||
        evt.type == Event::Type::Click ||
        evt.type == Event::Type::MouseWheel ||
        evt.type == Event::Type::KeyDown) {
        HideTooltip();
    }
    // While an overlay is shown it owns all pointer input (modal semantics);
    // the overlay widget itself decides whether to dismiss on outside clicks.
    const auto& input_root = overlay_ != nullptr ? overlay_ : root_;
    if (suppress_duplicate_click_ && evt.type != Event::Type::Click) {
        suppress_duplicate_click_ = false;
        synthesized_click_target_.reset();
    }

    if (evt.type == Event::Type::KeyDown && evt.key == KeyCode::Tab) {
        // A focused widget that consumes Tab itself (a code editor
        // indenting, a table moving cells) wins over focus cycling;
        // widgets that ignore it (TextInput returns false) keep the
        // classic Tab/Shift+Tab navigation.
        std::vector<std::shared_ptr<Widget>> focusable;
        CollectFocusable(input_root, true, focusable);
        const auto focused = std::find_if(
            focusable.begin(), focusable.end(),
            [](const std::shared_ptr<Widget>& widget) {
                return widget->IsFocused();
            });
        if (focused != focusable.end() && (*focused)->HandleEvent(evt)) {
            return true;
        }
        return MoveFocus(evt.is_shift);
    }

    switch (evt.type) {
    case Event::Type::MouseWheel: {
        auto target = FindHitTarget(input_root, evt.position, true);
        // Wheel events bubble up the parent chain so scroll containers can
        // react even when a leaf widget (slider, button) is under the cursor.
        while (target != nullptr) {
            if (target->HandleEvent(evt)) {
                return true;
            }
            target = target->GetParent();
        }
        return false;
    }
    case Event::Type::MouseMove: {
        last_pointer_position_ = evt.position;
        // While the left button is held, mouse messages stay routed to the
        // widget that received MouseDown (mouse-capture semantics), which is
        // what makes slider dragging work outside the widget bounds.
        const auto captured = left_mouse_down_target_.lock();
        const auto target = captured != nullptr
            ? captured
            : FindHitTarget(input_root, evt.position, true);
        // Deliberately NOT bubbled (unlike Click/MouseWheel): hover state
        // already reaches the deepest leaf via UpdateHover/SetHovered, so
        // no parent fallback is needed; and move events are high
        // frequency — walking ancestors on every unhandled move would run
        // each parent's hover bookkeeping per pixel moved. Drag capture
        // also relies on single-target routing.
        if (captured == nullptr) {
            UpdateHover(target);
        }
        if (target == nullptr) {
            return false;
        }
        return target->HandleEvent(evt);
    }
    case Event::Type::FileDrop: {
        // Route shell drops to the surface under the pointer, including its children.
        auto target = FindHitTarget(input_root, evt.position, true);
        for (auto widget = target ? target : input_root; widget; widget = widget->GetParent()) {
            if (widget->HandleEvent(evt)) return true;
        }
        return false;
    }
    case Event::Type::Click: {
        last_pointer_position_ = evt.position;
        const auto target = FindHitTarget(input_root, evt.position, true);
        if (suppress_duplicate_click_) {
            const auto synthesized_target = synthesized_click_target_.lock();
            const bool duplicate = evt.mouse_button == MouseButton::Left &&
                target == synthesized_target &&
                evt.position.x == synthesized_click_position_.x &&
                evt.position.y == synthesized_click_position_.y;
            suppress_duplicate_click_ = false;
            synthesized_click_target_.reset();
            if (duplicate) {
                return true;
            }
        }
        if (target == nullptr) {
            return false;
        }
        return DispatchClick(target, evt);
    }
    case Event::Type::MouseDown: {
        last_pointer_position_ = evt.position;
        const auto target = FindHitTarget(input_root, evt.position, true);
        if (evt.mouse_button == MouseButton::Left) {
            left_mouse_down_target_ = target;
        }
        UpdateHover(target);
        if (target == nullptr) {
            if (evt.mouse_button == MouseButton::Right && context_menu_handler_) {
                return context_menu_handler_(evt);
            }
            return false;
        }
        if (target->IsFocusable()) {
            SetFocusedWidget(target, FocusReason::kPointer);
        }
        const bool handled = target->HandleEvent(evt);
        // Right-clicks that no widget consumed bubble to the tree-level
        // context-menu handler (e.g. AudioPlayerWidget's menu).
        if (!handled && evt.mouse_button == MouseButton::Right &&
            context_menu_handler_) {
            return context_menu_handler_(evt);
        }
        return handled;
    }
    case Event::Type::MouseUp: {
        last_pointer_position_ = evt.position;
        const auto hit = FindHitTarget(input_root, evt.position, true);
        const auto pressed_target = left_mouse_down_target_.lock();
        if (evt.mouse_button == MouseButton::Left) {
            left_mouse_down_target_.reset();
            // Capture held hover frozen during the drag; refresh it now so
            // the widget under the cursor gets its highlight back.
            UpdateHover(hit);
        }
        const auto target = evt.mouse_button == MouseButton::Left &&
                pressed_target != nullptr
            ? pressed_target
            : hit;
        const bool released = target != nullptr && target->HandleEvent(evt);
        if (evt.mouse_button != MouseButton::Left ||
            hit == nullptr || hit != pressed_target) {
            return released;
        }

        Event click = event;
        click.type = Event::Type::Click;
        suppress_duplicate_click_ = true;
        synthesized_click_target_ = target;
        synthesized_click_position_ = evt.position;
        // The synthesized click bubbles exactly like a real Click so
        // behavior never depends on which path delivered it.
        return DispatchClick(target, click) || released;
    }
    case Event::Type::KeyDown:
    case Event::Type::KeyUp:
    case Event::Type::TextInput:
    case Event::Type::Focus:
    case Event::Type::Blur:
        break;
    }

    std::vector<std::shared_ptr<Widget>> focusable;
    CollectFocusable(input_root, true, focusable);
    const auto focused = std::find_if(
        focusable.begin(),
        focusable.end(),
        [](const std::shared_ptr<Widget>& widget) { return widget->IsFocused(); }
    );
    if (focused != focusable.end() && (*focused)->HandleEvent(evt)) {
        return true;
    }
    // Give the overlay root a last shot at keys the focused widget ignored
    // (e.g. Escape closing a Dialog while a child input has focus).
    if (overlay_ != nullptr && overlay_->HandleEvent(evt)) {
        return true;
    }
    // Global shortcuts: only reached when nothing focused consumed the key,
    // so typing in a TextInput never triggers transport shortcuts. A modal
    // overlay owns all input — shortcuts must not fire behind it.
    if (key_handler_ != nullptr && overlay_ == nullptr &&
        (evt.type == Event::Type::KeyDown || evt.type == Event::Type::KeyUp ||
         evt.type == Event::Type::TextInput)) {
        return key_handler_(evt);
    }
    return false;
}

bool WidgetTree::DispatchClick(
    const std::shared_ptr<Widget>& target,
    const Event& event) {
    // Click bubbles up the GetParent() chain — the same rule MouseWheel
    // already uses — so a leaf that doesn't handle clicks (a list Item,
    // a decorative label, a drawn-row gap) lets its container react
    // instead of the event dying at the leaf. The chain is a strict
    // parent walk, so it always terminates at the root; a widget can
    // never see the same click twice because only the first `true`
    // stops the walk.
    bool consumed = false;
    for (std::shared_ptr<Widget> widget = target; widget != nullptr;
         widget = widget->GetParent()) {
        if (widget->HandleEvent(event)) {
            consumed = true;
            break;
        }
    }
    if (!consumed) {
        // Dead click — the pre-bubbling rule: a directly hit focusable
        // widget still takes focus; anything else leaves focus alone.
        if (target->IsFocusable()) {
            SetFocusedWidget(target, FocusReason::kPointer);
        }
        return false;
    }
    // The click was handled: focus the first focusable widget on the
    // target→root path. Usually that's the target itself (same as
    // before); for inert children (list Items) focus lands on the
    // interactive container, so arrow-key navigation keeps working
    // after a row click. Note MouseDown already focused a focusable
    // target, so this only ever moves focus upward, never sideways.
    for (std::shared_ptr<Widget> widget = target; widget != nullptr;
         widget = widget->GetParent()) {
        if (widget->IsFocusable()) {
            SetFocusedWidget(widget, FocusReason::kPointer);
            break;
        }
    }
    return true;
}

void WidgetTree::ClearFocus(const std::shared_ptr<Widget>& widget) {
    if (widget == nullptr) {
        return;
    }
    widget->SetFocused(false);
    for (const auto& child : widget->GetChildren()) {
        ClearFocus(child);
    }
}


namespace {

// z-index ordering for paint and hit-test: both must agree or the user
// clicks a different widget than the one they see. Children without an
// explicit z-index keep document order (stable sort, z=auto == 0).
inline int ZIndexOf(const Widget& w) {
    const auto computed = w.GetComputedStyle();
    if (!computed) return 0;
    const std::string* v = computed->Get("z-index");
    if (v == nullptr || *v == "auto") return 0;
    try {
        return std::stoi(*v);
    } catch (...) {
        return 0;
    }
}

// Ascending z order for painting (low first, high paints on top).
inline std::vector<std::shared_ptr<Widget>> PaintOrder(
    const std::vector<std::shared_ptr<Widget>>& children) {
    // Fast path: no allocation reordering unless some child opts out of
    // document order - z-index is rare in practice.
    bool any = false;
    for (const auto& c : children) {
        if (c && ZIndexOf(*c) != 0) { any = true; break; }
    }
    if (!any) return children;
    std::vector<std::shared_ptr<Widget>> out = children;
    std::stable_sort(out.begin(), out.end(),
                     [](const std::shared_ptr<Widget>& a,
                        const std::shared_ptr<Widget>& b) {
                         return ZIndexOf(*a) < ZIndexOf(*b);
                     });
    return out;
}

}  // namespace

void WidgetTree::RenderSubtree(
    const std::shared_ptr<Widget>& widget,
    Rendering::Renderer& renderer,
    const Theme::Tokens& tokens,
    const std::vector<Layout::Rect>* cull,
    std::vector<RenderTransform>* transform_stack
) const {
    if (widget == nullptr || !widget->IsVisible()) {
        return;
    }

    // Skip subtrees that intersect NONE of the damage rects. The pad
    // covers draw overflow beyond widget bounds (focus rings, popover
    // shadows).
    if (cull != nullptr) {
        constexpr float kCullPad = 48.0f;
        const Layout::Rect& b = widget->GetBounds();
        bool intersects_any = false;
        for (const Layout::Rect& r : *cull) {
            if (b.x + b.width >= r.x - kCullPad &&
                b.x <= r.x + r.width + kCullPad &&
                b.y + b.height >= r.y - kCullPad &&
                b.y <= r.y + r.height + kCullPad) {
                intersects_any = true;
                break;
            }
        }
        if (!intersects_any) {
            ++frame_widget_stats_.culled;
            return;
        }
    }

    // Per-element compositing: the computed style may ask for an
    // offscreen layer (opacity / filter) or an affine transform —
    // remote render workers receive them as stream ops, so every
    // element's effects are evaluated process-side.
    float opacity = StyleFloat(*widget, "opacity", 1.0f);
    float keyframed_tx = 0.0f, keyframed_ty = 0.0f;
    float keyframed_sx = 1.0f, keyframed_sy = 1.0f;
    bool has_keyframed_transform = false;
    // CSS transition (bounded v1: opacity): the painted opacity chases
    // the computed target across frames. First paint initializes the
    // displayed value without animating - per spec there is no prior
    // value to transition from.
    if (const auto computed = widget->GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        // @keyframes animation: when bound, the keyframe-sampled
        // opacity overrides the computed one - animations win over
        // transitions per spec, so the transition machinery below
        // simply sees the animated value as its target and converges
        // instantly (same target every frame within a frame step).
        bool keyframed_opacity = false;
        if (!css.animation_name.empty() && css.animation_duration > 0.0f &&
            style_host_) {
            if (const auto* stops =
                    style_host_->FindKeyframes(css.animation_name)) {
                float& clock = keyframe_clocks_[widget.get()];
                clock += static_cast<float>(last_tick_dt_);
                const float t = clock - css.animation_delay;
                float progress = -1.0f;
                if (t >= 0.0f) {
                    const float cycle = t / css.animation_duration;
                    if (css.animation_iterations < 0.0f ||
                        cycle < css.animation_iterations) {
                        progress = cycle - std::floor(cycle);
                    } else {
                        // Finite completion: hold the end state
                        // (forwards fill approximation) and drop the
                        // clock so the map does not accumulate corpses.
                        progress = 1.0f;
                        keyframe_clocks_.erase(widget.get());
                    }
                }
                if (progress >= 0.0f) {
                    float sampled = opacity;
                    float ktx = 0.0f, kty = 0.0f, ksx = 1.0f, ksy = 1.0f;
                    if (CSS::SampleKeyframes(*stops, progress, &sampled,
                                             nullptr, &ktx, &kty,
                                             &ksx, &ksy)) {
                        bool declares_tf = false;
                        for (const auto& s : *stops) {
                            for (const auto& d : s.declarations) {
                                if (d.property == "transform") {
                                    declares_tf = true;
                                    break;
                                }
                            }
                            if (declares_tf) break;
                        }
                        if (declares_tf) {
                            keyframed_tx = ktx;
                            keyframed_ty = kty;
                            keyframed_sx = ksx;
                            keyframed_sy = ksy;
                            has_keyframed_transform = true;
                        }
                        opacity = sampled;
                        keyframed_opacity = true;
                        // Keep the parent repainting while any
                        // keyframe animation runs - same translucent
                        // repaint reasoning as the transition path.
                        if (const auto parent = widget->GetParent()) {
                            parent->Invalidate();
                        } else {
                            widget->Invalidate();
                        }
                    }
                }
            }
        }
        if (!keyframed_opacity &&
            css.transition_opacity && css.transition_duration &&
            *css.transition_duration > 0.0f) {
            const float target = opacity;
            auto it = transition_opacity_.find(widget.get());
            if (it == transition_opacity_.end()) {
                // First paint: no prior value, no animation (spec).
                transition_opacity_[widget.get()] = {target, target, 0.0f, target};
            } else {
                auto& anim = it->second;
                if (anim.target != target) {
                    // Retarget: the current displayed value becomes the
                    // new start, the clock restarts - the spec's
                    // reversing behavior in miniature.
                    anim.start = anim.current;
                    anim.target = target;
                    anim.elapsed = 0.0f;
                }
                const float total = *css.transition_duration +
                                    css.transition_delay;
                if (anim.elapsed < total &&
                    anim.current != target && last_tick_dt_ > 0.0) {
                    anim.elapsed += static_cast<float>(last_tick_dt_);
                    const float dur = *css.transition_duration;
                    // transition-delay: the clock runs but progress
                    // stays zero until the delay elapses.
                    const float p = std::clamp(
                        (anim.elapsed - css.transition_delay) / dur,
                        0.0f, 1.0f);
                    // linear or smoothstep - the standard cheap
                    // ease-in-out approximation.
                    const float eased = EvalTransitionEase(css, p);
                    anim.current = anim.start +
                                   (anim.target - anim.start) * eased;
                    opacity = anim.current;
                    if (p < 1.0f) {
                        // Keep repainting while the transition runs -
                        // through the PARENT: a translucent widget may
                        // not repaint over its own previous frame, or
                        // the opacity composites multiplicatively into
                        // the backdrop. The parent damage redraws what
                        // is underneath.
                        if (const auto parent = widget->GetParent()) {
                            parent->Invalidate();
                        } else {
                            widget->Invalidate();
                        }
                    } else {
                        // Converged: erase the entry. Finished
                        // transitions must not linger in the map -
                        // a dead widget's reused address would
                        // otherwise resurrect its animation state.
                        opacity = target;
                        transition_opacity_.erase(it);
                    }
                }
            }
        }
    }
    const float blur = [&] {
        const std::string* f = widget->StyleValue("filter");
        if (f == nullptr) {
            return 0.0f;
        }
        const auto open = f->find("blur(");
        if (open == std::string::npos) {
            return 0.0f;
        }
        try {
            return std::stof(f->substr(open + 5));
        } catch (...) {
            return 0.0f;
        }
    }();
    const bool layered = opacity < 1.0f || blur > 0.0f;
    RenderTransform local{};
    bool transformed = ParseStyleTransform(*widget, &local);
    if (has_keyframed_transform) {
        // @keyframes win over the computed transform per spec.
        local.tx = keyframed_tx;
        local.ty = keyframed_ty;
        local.a = keyframed_sx;
        local.d = keyframed_sy;
        transformed = true;
    }

    // CSS transform transition: the painted affine chases the computed
    // target. Same retarget/delay semantics as the opacity channel —
    // first paint initializes without animating (spec).
    if (const auto computed = widget->GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        if (css.transition_transform && css.transition_duration &&
            *css.transition_duration > 0.0f && transformed) {
            auto it = transition_transform_.find(widget.get());
            if (it == transition_transform_.end()) {
                transition_transform_[widget.get()] = {local, local, 0.0f, local};
            } else {
                auto& anim = it->second;
                const bool same_target =
                    anim.target.tx == local.tx && anim.target.ty == local.ty &&
                    anim.target.a == local.a && anim.target.d == local.d;
                if (!same_target) {
                    anim.start = anim.current;
                    anim.target = local;
                    anim.elapsed = 0.0f;
                }
                const float total = *css.transition_duration +
                                    css.transition_delay;
                const bool converged =
                    anim.current.tx == anim.target.tx &&
                    anim.current.ty == anim.target.ty &&
                    anim.current.a == anim.target.a &&
                    anim.current.d == anim.target.d;
                if (anim.elapsed < total && !converged &&
                    last_tick_dt_ > 0.0) {
                    anim.elapsed += static_cast<float>(last_tick_dt_);
                    const float p = std::clamp(
                        (anim.elapsed - css.transition_delay) /
                            *css.transition_duration,
                        0.0f, 1.0f);
                    const float eased = EvalTransitionEase(css, p);
                    anim.current.tx = anim.start.tx +
                        (anim.target.tx - anim.start.tx) * eased;
                    anim.current.ty = anim.start.ty +
                        (anim.target.ty - anim.start.ty) * eased;
                    anim.current.a = anim.start.a +
                        (anim.target.a - anim.start.a) * eased;
                    anim.current.d = anim.start.d +
                        (anim.target.d - anim.start.d) * eased;
                    local = anim.current;
                    if (p < 1.0f) {
                        if (const auto parent = widget->GetParent()) {
                            parent->Invalidate();
                        } else {
                            widget->Invalidate();
                        }
                    } else {
                        local = anim.target;
                        transition_transform_.erase(it);
                    }
                } else {
                    local = anim.current;
                }
            }
        }
    }

    // Every renderer state pushed below is unwound by this scope on
    // ALL exit paths — an exception must not leave the remote worker's
    // clip/transform/layer stacks unbalanced.
    ElementScope scope{renderer, transform_stack};
    if (transformed) {
        // Compose onto the parent's matrix so nested transforms
        // accumulate; siblings restore the parent transform on unwind.
        const RenderTransform parent =
            transform_stack->empty() ? RenderTransform{}
                                     : transform_stack->back();
        transform_stack->push_back(ComposeTransform(parent, local));
        scope.transformed = true;
        const RenderTransform& m = transform_stack->back();
        renderer.SetTransform(m.a, m.b, m.c, m.d, m.tx, m.ty);
    }
    if (layered) {
        renderer.PushLayer(opacity, 0u, blur);
        scope.layered = true;
    }

    try {
        // Universal box paint: background-color / border-* apply to
        // every widget without per-widget code — the CSS box model
        // paints these layers beneath the element's own content.
        // Widgets with their own surface treatment (buttons, inputs)
        // simply overpaint it; container-type widgets (panels, divs)
        // get their background for free.
        if (const auto computed = widget->GetComputedStyle()) {
            const auto css = CSS::ReadCssVisuals(*computed);
            // backdrop-filter / -xer-vibrancy: frosted glass — capture
            // and blur what is already painted beneath before any of
            // the widget's own pixels land.
            if (css.backdrop_blur > 0.0f) {
                renderer.DrawBackdropBlur(widget->bounds_,
                                          css.backdrop_blur);
            }
            // XER signature glow: a saturated halo beneath the widget,
            // painted as a zero-offset shadow pair — the second pass at
            // half radius intensifies the core the way a single blur
            // falloff cannot. Glow sits below regular box-shadows.
            if (css.glow_color && css.glow_radius > 0.0f) {
                Theme::Color gc = *css.glow_color;
                gc.a = std::min(1.0f, gc.a * css.glow_intensity);
                const auto& b = widget->bounds_;
                const float radius = css.radius.value_or(0.0f);
                renderer.DrawShadow(b, radius, css.glow_radius, gc,
                                    0.0f, 0.0f);
                Theme::Color core = gc;
                core.a = std::min(1.0f, core.a * 0.6f);
                renderer.DrawShadow(b, radius, css.glow_radius * 0.5f,
                                    core, 0.0f, 0.0f);
            }
            // Multi-shadow: CSS paints the first layer topmost, so
            // iteration runs back-to-front and later layers land on top.
            for (auto it = css.shadows.rbegin(); it != css.shadows.rend(); ++it) {
                if (it->color.a > 0.0f) {
                    // Spread expands the shadow geometry in every
                    // direction (negative contracts) before blur.
                    auto sr = widget->bounds_;
                    if (it->spread != 0.0f) {
                        sr.x -= it->spread;
                        sr.y -= it->spread;
                        sr.width += 2.0f * it->spread;
                        sr.height += 2.0f * it->spread;
                    }
                    renderer.DrawShadow(sr,
                                        css.radius.value_or(0.0f) +
                                            std::max(0.0f, it->spread),
                                        it->blur, it->color, it->x, it->y);
                }
            }
            bool keyframed_fill = false;
            Theme::Color animated_fill{};
            if (!css.animation_name.empty() &&
                css.animation_duration > 0.0f && style_host_) {
                if (const auto* stops =
                        style_host_->FindKeyframes(css.animation_name)) {
                    const auto clock_it = keyframe_clocks_.find(widget.get());
                    // The opacity path already advanced the clock this
                    // frame; reuse the same progress computation.
                    float clock = clock_it != keyframe_clocks_.end()
                        ? clock_it->second : css.animation_duration;
                    const float t = clock - css.animation_delay;
                    float progress = -1.0f;
                    if (t >= 0.0f) {
                        const float cycle = t / css.animation_duration;
                        progress = (css.animation_iterations < 0.0f ||
                                    cycle < css.animation_iterations)
                            ? cycle - std::floor(cycle)
                            : 1.0f;
                    }
                    if (progress >= 0.0f) {
                        Theme::Color sampled{};
                        if (CSS::SampleKeyframes(*stops, progress, nullptr,
                                                 &sampled)) {
                            animated_fill = sampled;
                            keyframed_fill = true;
                        }
                    }
                }
            }
            // No background-color means transparent, not the default-constructed opaque black (Color::a defaults to 1 so 3-component literals stay ergonomic).
            Theme::Color eff_fill = css.fill.value_or(Theme::Color{0.0f, 0.0f, 0.0f, 0.0f});
            if (keyframed_fill) eff_fill = animated_fill;
            if (css.hue_shift_rate != 0.0f && eff_fill.a > 0.0f) {
                // -xer-hue-shift: wall-clock driven so every shifting
                // widget rotates in sync; continuous repaints ride the
                // frame timer that is always active.
                const float secs =
                    std::chrono::duration<float>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count();
                float h, s, l;
                RgbToHsl(eff_fill.r, eff_fill.g, eff_fill.b, &h, &s, &l);
                float rr, gg, bb;
                HslToRgb(h + secs * css.hue_shift_rate, s, l,
                         &rr, &gg, &bb);
                eff_fill.r = rr;
                eff_fill.g = gg;
                eff_fill.b = bb;
                if (const auto parent = widget->GetParent()) {
                    parent->Invalidate();
                } else {
                    widget->Invalidate();
                }
            }
            if (eff_fill.a > 0.0f || !css.gradient_stops.empty()) {
                Theme::Color paint_fill = eff_fill;
                // background-color transition: channels chase the target
                // with the same tick-dt stepping the opacity path uses.
                if (!keyframed_fill &&
                    css.transition_fill && css.transition_duration &&
                    *css.transition_duration > 0.0f && last_tick_dt_ > 0.0) {
                    auto it = transition_fill_.find(widget.get());
                    if (it == transition_fill_.end()) {
                        transition_fill_[widget.get()] = {paint_fill,
                                                          paint_fill, 0.0f,
                                                          paint_fill};
                    } else {
                        auto& anim = it->second;
                        if (anim.target.r != paint_fill.r ||
                            anim.target.g != paint_fill.g ||
                            anim.target.b != paint_fill.b ||
                            anim.target.a != paint_fill.a) {
                            anim.start = anim.current;
                            anim.target = paint_fill;
                            anim.elapsed = 0.0f;
                        }
                        if (anim.elapsed < *css.transition_duration +
                                           css.transition_delay) {
                            anim.elapsed += static_cast<float>(last_tick_dt_);
                            const float dur = *css.transition_duration;
                            const float p = std::clamp(
                                (anim.elapsed - css.transition_delay) / dur,
                                0.0f, 1.0f);
                            const float eased = EvalTransitionEase(css, p);
                            auto mix = [&](float a, float b) {
                                return a + (b - a) * eased;
                            };
                            anim.current = {
                                mix(anim.start.r, anim.target.r),
                                mix(anim.start.g, anim.target.g),
                                mix(anim.start.b, anim.target.b),
                                mix(anim.start.a, anim.target.a)};
                            paint_fill = anim.current;
                            if (p < 1.0f) {
                                if (const auto parent = widget->GetParent()) {
                                    parent->Invalidate();
                                } else {
                                    widget->Invalidate();
                                }
                            } else {
                                // Converged: drop the entry - see the
                                // opacity path for why lingering state
                                // is a use-after-reuse hazard.
                                paint_fill = anim.target;
                                transition_fill_.erase(it);
                            }
                        }
                    }
                }
                if (!css.gradient_stops.empty()) {
                    // Negative angle is the radial sentinel — radial
                    // gradients have no axis angle.
                    if (css.gradient_angle < 0.0f) {
                        renderer.FillRectRadialGradient(
                            widget->bounds_, css.radius.value_or(0.0f),
                            css.gradient_stops);
                    } else {
                        renderer.FillRectLinearGradient(
                            widget->bounds_, css.radius.value_or(0.0f),
                            css.gradient_stops, css.gradient_angle);
                    }
                } else {
                    renderer.FillRect(widget->bounds_, paint_fill,
                                      css.radius.value_or(0.0f));
                }
            }
            // background-image: url() — stretched into the widget box
            // clipped to the border radius, between the fill and the
            // widget's own content.
            if (!css.background_image.empty()) {
                renderer.DrawImage(css.background_image, widget->bounds_,
                                   1.0f, css.radius.value_or(0.0f),
                                   css.background_fit);
            }
            // XER signature shimmer: a soft light band sweeping left to
            // right once per period, wall-clock synced across widgets.
            // Three alpha-graded bands approximate a gaussian falloff
            // without needing gradient primitives.
            if (css.shimmer_period > 0.0f) {
                const auto& b = widget->bounds_;
                if (b.width > 0.0f) {
                    const float secs =
                        std::chrono::duration<float>(
                            std::chrono::steady_clock::now()
                                .time_since_epoch()).count();
                    const float phase =
                        std::fmod(secs, css.shimmer_period) /
                        css.shimmer_period;
                    const float band_w = b.width * 0.25f;
                    // sweep range extended by the band on both sides so
                    // the shimmer fully enters and exits the widget.
                    const float cx = b.x - band_w +
                        phase * (b.width + 2.0f * band_w);
                    Theme::Color sc = css.shimmer_color.value_or(
                        Theme::Color{1.0f, 1.0f, 1.0f, 0.28f});
                    const float radius = css.radius.value_or(0.0f);
                    // core band + soft edges at third width each
                    const float third = band_w / 3.0f;
                    Theme::Color edge = sc;
                    edge.a *= 0.35f;
                    Theme::Color mid = sc;
                    mid.a *= 0.7f;
                    // Bands are clipped to the widget's own box: the
                    // sweep slides in from and out to the edges, but a
                    // shimmer must never paint outside its element.
                    auto clamp_band = [&](float bx) {
                        const float x0 = std::max(bx, b.x);
                        const float x1 = std::min(bx + third, b.x + b.width);
                        return Layout::Rect{x0, b.y,
                                            std::max(0.0f, x1 - x0),
                                            b.height};
                    };
                    renderer.FillRect(clamp_band(cx), edge, radius);
                    renderer.FillRect(clamp_band(cx + third), mid, radius);
                    renderer.FillRect(clamp_band(cx + 2.0f * third), sc,
                                      radius);
                    if (const auto parent = widget->GetParent()) {
                        parent->Invalidate();
                    } else {
                        widget->Invalidate();
                    }
                }
            }
            if (css.stroke && css.stroke->a > 0.0f) {
                Theme::Color paint_stroke = *css.stroke;
                // border-color transition: same chase/interpolate/erase
                // discipline as the fill channel.
                if (css.transition_border && css.transition_duration &&
                    *css.transition_duration > 0.0f && last_tick_dt_ > 0.0) {
                    auto it = transition_border_.find(widget.get());
                    if (it == transition_border_.end()) {
                        transition_border_[widget.get()] = {paint_stroke,
                            paint_stroke, 0.0f, paint_stroke};
                    } else {
                        auto& anim = it->second;
                        if (anim.target.r != paint_stroke.r ||
                            anim.target.g != paint_stroke.g ||
                            anim.target.b != paint_stroke.b ||
                            anim.target.a != paint_stroke.a) {
                            anim.start = anim.current;
                            anim.target = paint_stroke;
                            anim.elapsed = 0.0f;
                        }
                        if (anim.elapsed < *css.transition_duration +
                                           css.transition_delay) {
                            anim.elapsed += static_cast<float>(last_tick_dt_);
                            const float p = std::clamp(
                                (anim.elapsed - css.transition_delay) /
                                    *css.transition_duration,
                                0.0f, 1.0f);
                            const float eased = EvalTransitionEase(css, p);
                            auto mix = [&](float a, float b) {
                                return a + (b - a) * eased;
                            };
                            anim.current = {
                                mix(anim.start.r, anim.target.r),
                                mix(anim.start.g, anim.target.g),
                                mix(anim.start.b, anim.target.b),
                                mix(anim.start.a, anim.target.a)};
                            paint_stroke = anim.current;
                            if (p < 1.0f) {
                                if (const auto parent = widget->GetParent()) {
                                    parent->Invalidate();
                                } else {
                                    widget->Invalidate();
                                }
                            } else {
                                paint_stroke = anim.target;
                                transition_border_.erase(it);
                            }
                        }
                    }
                }
                const float bw = css.stroke_width.value_or(1.0f);
                if (bw > 0.0f) {
                    renderer.StrokeRectDashed(widget->bounds_, paint_stroke,
                                              bw, css.radius.value_or(0.0f),
                                              css.stroke_dash.value_or(0));
                }
            }
        }
        widget->Render(renderer, tokens);
        // Universal focus outline: outline-color/width paint outside
        // the widget box for the focused widget only - zero cost for
        // unfocused widgets and zero per-widget code, mirroring how
        // browsers treat outline as a non-layout visual layer.
        if (widget->IsFocused()) {
            if (const auto computed = widget->GetComputedStyle()) {
                const auto css = CSS::ReadCssVisuals(*computed);
                if (css.outline_color && css.outline_color->a > 0.0f) {
                    const float w = css.outline_width.value_or(2.0f);
                    // outline-offset widens the gap between the border
                    // edge and the ring (negative pulls it inward).
                    const float off = w + css.outline_offset.value_or(0.0f);
                    const auto& b = widget->bounds_;
                    renderer.StrokeRectDashed({b.x - off, b.y - off,
                                               b.width + 2.0f * off,
                                               b.height + 2.0f * off},
                                              *css.outline_color, w,
                                              css.radius.value_or(0.0f) + off,
                                              css.outline_dash);
                }
            }
        }
        ++frame_widget_stats_.painted;
    } catch (const std::exception& error) {
        // Tag the failure with the widget so render errors are
        // self-diagnosing (type, bounds, debug text).
        const auto& b = widget->GetBounds();
        throw std::runtime_error(std::format(
            "{} render failed at ({:.1f},{:.1f} {:.1f}x{:.1f}) "
            "text='{}': {}",
#ifdef XER_UI_STANDALONE
            typeid(*widget).name(),
#else
            Debug::internal::QualifiedName(*widget),
#endif
            b.x, b.y,
            b.width, b.height, widget->GetDebugText(), error.what()));
    }
    bool clips = widget->clips_children_;
    if (!clips) {
        // CSS overflow: hidden/scroll/clip (on either axis - the spec
        // combination with one visible axis is not representable as a
        // simple rect clip) forces the same child clip the widget flag
        // would, universally and without per-widget code.
        if (const auto computed = widget->GetComputedStyle()) {
            const auto hidden_axis = [](const std::string* v) {
                return v != nullptr &&
                       (*v == "hidden" || *v == "clip" || *v == "scroll");
            };
            clips = hidden_axis(computed->Get("overflow")) ||
                    hidden_axis(computed->Get("overflow-x")) ||
                    hidden_axis(computed->Get("overflow-y"));
        }
    }
    if (clips) {
        renderer.PushClip(widget->bounds_);
        scope.clipped = true;
    }
    for (const auto& child : PaintOrder(widget->GetChildren())) {
        RenderSubtree(child, renderer, tokens, cull, transform_stack);
    }
    // ~ElementScope pops clip → transform → layer in reverse order.
}

void WidgetTree::CollectFocusable(
    const std::shared_ptr<Widget>& widget,
    bool ancestors_available,
    std::vector<std::shared_ptr<Widget>>& widgets
) const {
    if (widget == nullptr || !ancestors_available ||
        !widget->IsVisible() || !widget->IsEnabled()) {
        return;
    }

    if (widget->IsFocusable()) {
        widgets.push_back(widget);
    }
    for (const auto& child : widget->GetChildren()) {
        CollectFocusable(child, true, widgets);
    }
}

std::shared_ptr<Widget> WidgetTree::FindHitTarget(
    const std::shared_ptr<Widget>& widget,
    const Layout::Point& position,
    bool ancestors_available
) const {
    if (widget == nullptr || !ancestors_available ||
        !widget->IsVisible() || !widget->IsEnabled()) {
        return nullptr;
    }

    // Clipping containers (scroll views) reject input outside their bounds
    // before descending into children whose layout rects may overflow.
    if (widget->clips_children_ && !widget->bounds_.Contains(position)) {
        return nullptr;
    }

    const auto ordered = PaintOrder(widget->GetChildren());
    for (auto child = ordered.rbegin(); child != ordered.rend(); ++child) {
        if (auto hit = FindHitTarget(*child, position, true)) {
            return hit;
        }
    }
    // pointer-events: none - the widget itself is transparent to input
    // while its children (which may re-enable events) still hit-test
    // normally above. The property inherits through the computed style,
    // so each node's own value decides.
    if (!widget->bounds_.Contains(position)) {
        return nullptr;
    }
    if (const auto computed = widget->GetComputedStyle()) {
        if (CSS::ReadCssVisuals(*computed).pointer_events_none) {
            return nullptr;
        }
    }
    return widget;
}

bool WidgetTree::MoveFocus(bool backwards) {
    std::vector<std::shared_ptr<Widget>> focusable;
    const auto& focus_root = overlay_ != nullptr ? overlay_ : root_;
    CollectFocusable(focus_root, true, focusable);
    if (focusable.empty()) {
        return false;
    }

    const auto current = std::find_if(
        focusable.begin(),
        focusable.end(),
        [](const std::shared_ptr<Widget>& widget) { return widget->IsFocused(); }
    );

    std::size_t next = 0;
    if (current == focusable.end()) {
        next = backwards ? focusable.size() - 1 : 0;
    } else {
        const auto index = static_cast<std::size_t>(std::distance(focusable.begin(), current));
        next = backwards
            ? (index + focusable.size() - 1) % focusable.size()
            : (index + 1) % focusable.size();
    }
    SetFocusedWidget(focusable[next], FocusReason::kTraversal);
    return true;
}

bool WidgetTree::AdvanceFocus(bool reverse) {
    return MoveFocus(reverse);
}

std::shared_ptr<Widget> WidgetTree::GetFocusedWidget() const {
    if (auto focused = FindFocused(root_); focused != nullptr) {
        return focused;
    }
    return FindFocused(overlay_);
}

void WidgetTree::RequestFocus(const std::shared_ptr<Widget>& widget) {
    SetFocusedWidget(widget, FocusReason::kProgrammatic);
}

std::shared_ptr<Widget> WidgetTree::FindFocused(
    const std::shared_ptr<Widget>& widget) const {
    if (widget == nullptr) {
        return nullptr;
    }
    if (widget->IsFocused()) {
        return widget;
    }
    for (const auto& child : widget->GetChildren()) {
        if (auto focused = FindFocused(child); focused != nullptr) {
            return focused;
        }
    }
    return nullptr;
}

void WidgetTree::SetFocusedWidget(
    const std::shared_ptr<Widget>& widget,
    FocusReason reason) {
    auto previous = FindFocused(root_);
    if (previous == nullptr) {
        previous = FindFocused(overlay_);
    }
    if (previous == widget) {
        // Same widget, possibly a new reason — a traversal landing on the
        // already-focused widget still upgrades pointer focus so the ring
        // appears when the user starts tabbing.
        if (widget != nullptr) {
            widget->SetFocused(true, reason);
        }
        return;
    }
    ClearFocus(root_);
    ClearFocus(overlay_);
    if (widget != nullptr) {
        widget->SetFocused(true, reason);
    }
    // Per-widget Focus/Blur notification — views' FocusManager delivers
    // both on every tree-level change; ours previously only fired on
    // window activation (WM_SETFOCUS/KILLFOCUS). Delivered AFTER the
    // flags settle so handlers read a consistent IsFocused().
    if (previous != nullptr) {
        Event blur;
        blur.type = Event::Type::Blur;
        previous->HandleEvent(blur);
    }
    // The Blur handler may have re-moved focus — only deliver Focus when
    // the request still stands.
    if (widget != nullptr && widget->IsFocused()) {
        Event focus;
        focus.type = Event::Type::Focus;
        widget->HandleEvent(focus);
    }
}

bool WidgetTree::ConsumeDirtyPaint() {
    const bool root_dirty = root_ != nullptr && root_->paint_dirty_;
    const bool overlay_dirty = overlay_ != nullptr && overlay_->paint_dirty_;
    const bool passive_dirty =
        passive_overlay_ != nullptr && passive_overlay_->paint_dirty_;
    if (!root_dirty && !overlay_dirty && !passive_dirty) {
        return false;
    }
    ClearPaintDirty(root_);
    ClearPaintDirty(overlay_);
    ClearPaintDirty(passive_overlay_);
    return true;
}

void WidgetTree::AddDamageRect(Layout::Rect rect) {
    if (rect.width <= 0.0f || rect.height <= 0.0f) {
        return;
    }
    // Inflate for focus rings, popover shadows (~16px) and AA fringe.
    constexpr float kPad = 24.0f;
    rect.x -= kPad;
    rect.y -= kPad;
    rect.width += 2.0f * kPad;
    rect.height += 2.0f * kPad;
    MergeDamageRect(&pending_damage_, rect);
}

void WidgetTree::MergeDamageRect(std::vector<Layout::Rect>* rects,
                                 const Layout::Rect& rect) {
    if (rects == nullptr || rect.width <= 0.0f || rect.height <= 0.0f) {
        return;
    }
    // Nearly-touching rects coalesce so a widget invalidating two adjacent
    // strips doesn't fragment the list (the gap is small relative to the
    // 24px inflation applied by AddDamageRect).
    constexpr float kMergeGap = 4.0f;
    for (Layout::Rect& r : *rects) {
        if (rect.x <= r.x + r.width + kMergeGap &&
            rect.x + rect.width >= r.x - kMergeGap &&
            rect.y <= r.y + r.height + kMergeGap &&
            rect.y + rect.height >= r.y - kMergeGap) {
            r = r.Union(rect);
            return;
        }
    }
    if (rects->size() < kMaxDamageRects) {
        rects->push_back(rect);
        return;
    }
    // Over the cap: fold into the closest existing rect (smallest union
    // area) — merging the closest pair keeps scattered small
    // invalidations from degenerating into one near-fullscreen rect.
    std::size_t best = 0;
    float best_area = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < rects->size(); ++i) {
        const Layout::Rect u = (*rects)[i].Union(rect);
        const float area = u.width * u.height;
        if (area < best_area) {
            best_area = area;
            best = i;
        }
    }
    (*rects)[best] = (*rects)[best].Union(rect);
}

WidgetTree::DamageRegion WidgetTree::ConsumeDamageRect() {
    DamageRegion out;
    out.valid = !pending_damage_.empty();
    out.rects = std::move(pending_damage_);
    pending_damage_ = {};
    return out;
}

bool WidgetTree::ConsumeLayoutRequest() {
    const bool root_dirty = root_ != nullptr && root_->layout_dirty_;
    const bool overlay_dirty = overlay_ != nullptr && overlay_->layout_dirty_;
    const bool passive_dirty =
        passive_overlay_ != nullptr && passive_overlay_->layout_dirty_;
    if (!root_dirty && !overlay_dirty && !passive_dirty) {
        return false;
    }
    ClearLayoutDirty(root_);
    ClearLayoutDirty(overlay_);
    ClearLayoutDirty(passive_overlay_);
    return true;
}

void WidgetTree::ClearPaintDirty(const std::shared_ptr<Widget>& widget) {
    if (widget == nullptr) {
        return;
    }
    widget->paint_dirty_ = false;
    for (const auto& child : widget->GetChildren()) {
        ClearPaintDirty(child);
    }
}

void WidgetTree::ClearLayoutDirty(const std::shared_ptr<Widget>& widget) {
    if (widget == nullptr) {
        return;
    }
    widget->layout_dirty_ = false;
    for (const auto& child : widget->GetChildren()) {
        ClearLayoutDirty(child);
    }
}

void WidgetTree::ClearHover() {
    UpdateHover(nullptr);
}

void WidgetTree::CancelPointerCapture() {
    const auto target = left_mouse_down_target_.lock();
    left_mouse_down_target_.reset();
    suppress_duplicate_click_ = false;
    synthesized_click_target_.reset();
    if (target != nullptr) {
        // Deliver a synthetic MouseUp so widgets end their drag/press state
        // (slider dragging_, scrollbar dragging_, button held_) instead of
        // waiting for an up event that will never arrive.
        Event up;
        up.type = Event::Type::MouseUp;
        up.mouse_button = MouseButton::Left;
        up.position = last_pointer_position_;
        target->HandleEvent(up);
    }
    const auto& input_root = overlay_ != nullptr ? overlay_ : root_;
    UpdateHover(FindHitTarget(input_root, last_pointer_position_, true));
}

void WidgetTree::UpdateHover(const std::shared_ptr<Widget>& target) {
    const auto current = hovered_widget_.lock();
    if (current == target) {
        return;
    }
    if (current != nullptr) {
        current->SetHovered(false);
    }
    if (target != nullptr) {
        target->SetHovered(true);
    }
    hovered_widget_ = target;
    // Hover moved: restart the tooltip delay; dismiss a tooltip that was
    // anchored to a different widget.
    hover_time_ = 0.0;
    dwell_position_ = last_pointer_position_;
    if (tooltip_shown_ && tooltip_target_.lock() != target) {
        HideTooltip();
    }
}

void WidgetTree::HideTooltip() {
    tooltip_shown_ = false;
    tooltip_target_.reset();
    hover_time_ = 0.0;
    passive_overlay_.reset();
}

void WidgetTree::ShowTooltipFor(const std::shared_ptr<Widget>& target) {
    if (target == nullptr || target->GetTooltip().empty()) {
        return;
    }
    auto tip = Tooltip::Create(target->GetTooltip());
    tip->SetAnchor(target->GetBounds());
    tip->SetTreeRecursive(this);
    tip->SetBounds(last_bounds_);
    // Tooltip::Layout(bounds) hides the base two-arg overload; the base
    // version only delegates to it anyway and Tooltip has no children.
    tip->Layout(last_bounds_);
    passive_overlay_ = std::move(tip);
    tooltip_target_ = target;
    tooltip_shown_ = true;
    tooltip_warm_clock_ = 0.0;
    dwell_position_ = last_pointer_position_;
}

std::uint64_t WidgetTree::StartRequestAnimation(
    std::function<void(double)> callback) {
    if (!callback) {
        return 0;
    }
    const std::uint64_t id = next_raf_id_++;
    raf_callbacks_.emplace(id, std::move(callback));
    return id;
}

void WidgetTree::CancelRequestAnimation(std::uint64_t id) {
    raf_callbacks_.erase(id);
}

void WidgetTree::Tick(double dt_seconds) {
    last_tick_dt_ = dt_seconds;
    if (!raf_callbacks_.empty()) {
        // Snapshot first: callbacks may subscribe or cancel reentrantly —
        // mutations apply next frame. An id cancelled mid-frame by an
        // earlier sibling is skipped rather than resurrected.
        std::vector<std::pair<std::uint64_t, std::function<void(double)>>>
            snapshot(raf_callbacks_.begin(), raf_callbacks_.end());
        for (const auto& [id, callback] : snapshot) {
            if (!raf_callbacks_.contains(id)) {
                continue;
            }
            try {
                callback(dt_seconds);
            } catch (const std::exception& error) {
                Diagnostics::LogError(
                    "ui", "requestAnimationFrame callback %llu failed: %s",
                    static_cast<unsigned long long>(id), error.what());
            } catch (...) {
                Diagnostics::LogError(
                    "ui", "requestAnimationFrame callback %llu failed: unknown",
                    static_cast<unsigned long long>(id));
            }
        }
    }
    if (tooltip_shown_) {
        const auto target = tooltip_target_.lock();
        const bool still_valid =
            target != nullptr && !target->GetTooltip().empty() &&
            target->IsEnabled() && target->IsEffectivelyVisible() &&
            overlay_ == nullptr;
        if (still_valid) {
            // Track the anchor widget (e.g. while a ScrollArea moves it).
            if (auto tip =
                    std::dynamic_pointer_cast<Tooltip>(passive_overlay_)) {
                tip->SetAnchor(target->GetBounds());
            }
            if (passive_overlay_ != nullptr) {
                passive_overlay_->TickTree(dt_seconds);
            }
            return;
        }
        HideTooltip();
    }
    if (overlay_ != nullptr) {
        overlay_->TickTree(dt_seconds);
        return; // modal layer owns interaction; no hover tooltips meanwhile
    }
    const auto target = hovered_widget_.lock();
    if (target == nullptr || target->GetTooltip().empty() ||
        !target->IsEnabled() || !target->IsEffectivelyVisible() ||
        left_mouse_down_target_.lock() != nullptr) {
        hover_time_ = 0.0;
        return;
    }
    // Intent is a stopped cursor: significant drift restarts the dwell.
    constexpr float kDriftResetPx = 5.0f;
    const float dx = last_pointer_position_.x - dwell_position_.x;
    const float dy = last_pointer_position_.y - dwell_position_.y;
    if (dx * dx + dy * dy > kDriftResetPx * kDriftResetPx) {
        hover_time_ = 0.0;
        dwell_position_ = last_pointer_position_;
    }
    hover_time_ += dt_seconds;
    // Warm-up/cool-down convention: once one tooltip was shown the user
    // is exploring — sibling tooltips appear almost immediately within
    // the warm window instead of demanding the full dwell again.
    const double delay = tooltip_warm_clock_ < 2.0 ? 0.1 : 0.5;
    if (hover_time_ >= delay) {
        ShowTooltipFor(target);
    }
    tooltip_warm_clock_ += dt_seconds;
}

} // namespace XER::UI::Widgets
