#ifndef XER_UI_STYLE_STYLE_VALUES_H
#define XER_UI_STYLE_STYLE_VALUES_H

#include "content/css/style_rule.h"
#include <vector>
#include <optional>
#include <string>
#include <string_view>

#include "theme/color.h"
#include "theme/tokens.h"
#include "rendering/renderer.h"

namespace XER::Content::CSS {
class ComputedStyle;
}

namespace XER::UI::CSS {

// CSS value parsers + theme mapping used by WidgetStyleHost consumers.
// Supported:
//   colors  — #rgb, #rgba, #rrggbb, #rrggbbaa, rgb()/rgba(), and the
//             common named colors (transparent, white, black, red...).
//   lengths — plain number (px), px, pt (×96/72), em/rem (×em_base).
std::optional<Theme::Color> ParseColor(std::string_view value);
std::optional<float> ParseLength(std::string_view value,
                                 float em_base = 16.0f);

// Maps design-token CSS properties onto Theme::Tokens (call from a
// WidgetStyleHost apply callback on the root widget, or on any widget
// overriding theme metrics). Recognized properties:
//   background-color, color|foreground, surface, muted, panel,
//   border-color, accent-color, accent-foreground, focus-ring-color,
//   secondary, hover, ring, danger-color, danger-foreground, input,
//   pressed, disabled, selection, radius, radius-small, radius-large,
//   spacing-small|medium|large, font-size|font-body, font-small,
//   font-title.
void ApplyComputedToTokens(const Content::CSS::ComputedStyle& style,
                           Theme::Tokens* tokens);

// Per-widget visual overrides — the consumption half of the CSS bridge.
// Widgets call this in Render after computing their state-driven colors;
// explicit CSS properties then win over theme/state defaults. Pseudo-state
// variants (:hover/:active) need no special handling here — the engine
// already recalculates into a different ComputedStyle for those states.
struct CssVisualOverrides {
    std::optional<Theme::Color> fill;     // background-color
    std::optional<Theme::Color> stroke;   // border-color
    std::optional<Theme::Color> text;     // color
    std::optional<float> radius;          // border-radius
    std::optional<float> stroke_width;    // border-width
    // border-style: 0=solid 1=dashed 2=dotted (none/hidden suppress
    // the border entirely by clearing stroke at consumption time).
    std::optional<int> stroke_dash;
    std::optional<float> font_size;       // font-size
    std::optional<float> padding;         // padding (uniform shorthand)
    // text-align: 0=left (default), 1=center, 2=right. Only the values
    // meaningful for single-line widget text are mapped; justify/start/
    // end collapse onto the default so theme behavior survives.
    std::optional<int> text_align;
    std::optional<std::string> font_family;  // font-family (first face)
    std::optional<int> font_weight;          // font-weight 100..900
    // text-transform: 0=none, 1=uppercase, 2=lowercase, 3=capitalize.
    // full-width/full-size-kana have no meaning in the widget set's
    // single-line Latin-focused text and collapse onto none.
    std::optional<int> text_transform;
    // text-decoration-line bits: 1=underline, 2=line-through. The
    // shorthand's color/style/thickness components are not consumed
    // by the widget set yet; overline has no meaning in single-line
    // widget text and is dropped.
    std::optional<int> text_decoration;
    // font-style: true for italic/oblique (oblique angles not consumed).
    std::optional<bool> italic;
    // box-shadow: first shadow only (comma lists and inset not consumed;
    // spread folded into blur). Zero-length offsets still paint - the
    // ambient shadow case.
    // outline-color/width: painted by the compositor as a focus ring
    // outside the widget box (universal, mirrors the browser behavior
    // of outline not affecting layout).
    // letter-spacing in device-independent pixels; consumed into
    // TextStyle by ApplyCssTextOverrides and applied through
    // IDWriteTextLayout1::SetCharacterSpacing at render time.
    std::optional<float> letter_spacing;
    // pointer-events: none - hit testing passes through the widget.
    bool pointer_events_none = false;
    // text-overflow: ellipsis.
    bool ellipsis = false;
    // line-height resolved to px.
    std::optional<float> line_height;
    // caret-color for editable text widgets.
    std::optional<Theme::Color> caret_color;
    // outline-style: 0 solid, 1 dashed, 2 dotted.
    int outline_dash = 0;
    // direction: rtl.
    bool rtl = false;
    float text_indent = 0.0f;   // first-line indent, px (0 = none)
    bool nowrap = false;
    // cursor: 0=default(auto), 1=pointer, 2=text, 3=grab, 4=move,
    // 5=not-allowed, 6=crosshair, 7=ew-resize, 8=ns-resize. Read by
    // the window's WM_SETCURSOR handler through the hovered widget's
    // computed style (the property inherits per CSS).
    std::optional<int> cursor;
    std::optional<Theme::Color> outline_color;
    std::optional<float> outline_width;
    std::optional<float> outline_offset;  // gap outside the border edge
    // @keyframes binding (animation shorthand): empty name = none.
    std::string animation_name;
    float animation_duration = 0.0f;   // seconds
    float animation_delay = 0.0f;      // seconds
    float animation_iterations = 1.0f; // -1 = infinite
    // XER signature: -xer-glow <color> <radius> — a saturated halo
    // behind the widget (zero-offset shadow pair). Browsers achieve
    // this only by abusing box-shadow; XER makes it a first-class
    // effect with intensity control.
    std::optional<Theme::Color> glow_color;
    float glow_radius = 0.0f;
    float glow_intensity = 1.0f;
    // XER signature: -xer-hue-shift <deg-per-second> — continuous hue
    // rotation of the widget fill. 0 = off. Browsers approximate this
    // only with filter animations; XER applies it as a first-class
    // paint-time color transform.
    float hue_shift_rate = 0.0f;
    // XER signature: -xer-shimmer <period-seconds> — a light band
    // sweeping across the widget once per period; 0 = off. The
    // signature loading/premium effect, wall-clock synchronized.
    float shimmer_period = 0.0f;
    // -xer-shimmer-color override; default soft white.
    std::optional<Theme::Color> shimmer_color;
    // linear-gradient() fill: when non-empty, overrides the solid fill.
    std::vector<std::pair<float, Theme::Color>> gradient_stops;
    float gradient_angle = 180.0f;  // deg clockwise from 12 o'clock
    // backdrop-filter: blur(Npx) — frosted glass behind the widget.
    float backdrop_blur = 0.0f;
    // background-image: url(...) — filesystem path, empty = none.
    std::string background_image;
    // background-size fit mode: 0 stretch (default), 1 cover, 2 contain.
    int background_fit = 0;
    // CSS transitions (bounded v1: opacity only). transition_duration
    // seconds; transition_opacity true when the property list names
    // opacity or "all"; transition_ease 0=linear 1=ease(smoothstep).
    // Interpolation runs in the compositor: the painted opacity chases
    // the computed target across frames.
    std::optional<float> transition_duration;
    bool transition_opacity = false;
    // transition-property names background-color (or "all"): the fill
    // chase-interpolates per channel with the same timing as opacity.
    bool transition_fill = false;
    bool transition_transform = false;
    bool transition_border = false;
    int transition_ease = 1;  // 4 = XER spring() physics timing
    // spring(stiffness damping) parameters, mass normalized to 1.
    // Defaults match a snappy but settled UI spring.
    float spring_stiffness = 170.0f;
    float spring_damping = 20.0f;
    // transition-timing-function as cubic-bezier control points
    // (x1,y1,x2,y2); the ease presets resolve to their spec curves.
    float bezier[4] = {0.25f, 0.1f, 0.25f, 1.0f};
    // steps() timing: count + jump term (0=end/default 1=start
    // 2=none 3=both); active when transition_ease == 3.
    int steps_count = 1;
    int steps_jump = 0;
    // transition-delay in seconds (0 = start immediately).
    float transition_delay = 0.0f;
    // box-shadow layers in paint order (first specified = topmost).
    // Empty when no shadow applies; spread stays folded into blur and
    // inset remains unparsed - both documented simplifications.
    struct ShadowLayer {
        Theme::Color color;
        float x = 0.0f;
        float y = 0.0f;
        float blur = 0.0f;
        float spread = 0.0f;
    };
    std::vector<ShadowLayer> shadows;
    // text-shadow layers (same grammar as box-shadow).
    std::vector<ShadowLayer> text_shadows;
    // accent-color: the CSS form-control tint (checkbox/radio/range/
    // progress). Distinct from the :root token cascade - this one is
    // per-widget like the spec says.
    std::optional<Theme::Color> accent;
    bool any() const {
        return fill || stroke || text || radius || stroke_width ||
               stroke_dash ||
               font_size || padding || text_align || font_family ||
               font_weight || accent || text_transform || text_decoration || italic || !shadows.empty() || outline_color || cursor || letter_spacing || transition_duration;
    }
};
// Reads the visual properties understood by widgets. Absent/unparsable
// values stay nullopt so theme colors survive.
CssVisualOverrides ReadCssVisuals(const Content::CSS::ComputedStyle& style);

// One-call text consumption for widgets: overlays every text-ish CSS
// property (color/font-size/weight/family/decoration/italic) onto an
// already-constructed TextStyle. Widgets keep their theme defaults as
// the base and call this once - the batch alternative to hand-rolling
// the same six if-statements in 90+ widgets.
void ApplyCssTextOverrides(const Content::CSS::ComputedStyle& style,
                           Rendering::TextStyle* text_style);
// Applies a parsed text-transform value (see CssVisualOverrides) to a
// string; ASCII-fast, multi-byte UTF-8 passes through unchanged since
// toupper/tolower only touch single-byte range characters.
std::string ApplyTextTransform(std::string_view text, int transform);

// Samples a @keyframes table at |progress| (0..1): linearly
// interpolates opacity and background-color between the surrounding
// stops. Returns false when the table is empty. Stops missing a
// property leave that channel untouched.
bool SampleKeyframes(const std::vector<Content::CSS::KeyframeStop>& stops,
                     float progress,
                     float* opacity,
                     Theme::Color* fill,
                     float* tx = nullptr, float* ty = nullptr,
                     float* scale_x = nullptr, float* scale_y = nullptr);

}  // namespace XER::UI::CSS

#endif  // XER_UI_STYLE_STYLE_VALUES_H
