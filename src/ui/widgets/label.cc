#include "label.h"
#include "style/style_values.h"

#include <algorithm>
#include <utility>

#include "rendering/renderer.h"
#include "theme/tokens.h"

namespace XER::UI::Widgets {
namespace {

constexpr std::string_view kEllipsis = "\xE2\x80\xA6";  // U+2026

// The pre-measurement char-width estimate — kept ONLY as the fallback
// when neither an installed measure target nor a Render-populated
// cache exists (headless layouts before first paint).
constexpr float kEstimatedCharWidth = 7.7f;
constexpr float kEstimatedLineHeight = 18.0f;

std::size_t Utf8Length(std::string_view text) {
    std::size_t count = 0;
    for (const unsigned char byte : text) {
        if ((byte & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

} // namespace

Label::Label(std::string text, bool muted)
    : text_(std::move(text))
    , muted_(muted) {
    SetFocusable(false);
}

void Label::SetText(std::string text) {
    if (text_ == text) {
        return;
    }
    text_ = std::move(text);
    measured_valid_ = false;
    Invalidate();
    RequestLayout();
}

const std::string& Label::GetText() const {
    return text_;
}

void Label::SetMuted(bool muted) {
    if (muted_ == muted) {
        return;
    }
    muted_ = muted;
    Invalidate();
}

bool Label::IsMuted() const {
    return muted_;
}

void Label::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    Theme::Color text_color =
        !IsEnabled() || muted_ ? tokens.muted : tokens.foreground;
    float font_size = tokens.font_body;
    int text_align = 0;  // 0 left, 1 center, 2 right
    int font_weight = 400;
    int text_transform = 0;
    int text_decoration = 0;
    bool italic = false;
    std::string font_family;
    // CSS bridge: explicit color/font-size win over theme+muted state.
    if (const auto computed = GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        if (css.text) text_color = *css.text;
        if (css.font_size) font_size = *css.font_size;
        if (css.text_align) text_align = *css.text_align;
        if (css.font_family) font_family = *css.font_family;
        if (css.font_weight) font_weight = *css.font_weight;
        if (css.text_transform) text_transform = *css.text_transform;
        if (css.text_decoration) text_decoration = *css.text_decoration;
        if (css.italic) italic = *css.italic;
    }
    // text-transform applies before measuring so layout sees the true
    // ink extents of the glyphs actually drawn.
    const std::string display_text =
        CSS::ApplyTextTransform(text_, text_transform);
    Rendering::TextStyle style{
        text_color,
        font_size,
        font_weight
    };
    style.family = font_family;
    style.underline = (text_decoration & 1) != 0;
    style.strikethrough = (text_decoration & 2) != 0;
    style.italic = italic;
    // Populate the measure cache so GetMinSize/GetPreferredSize report
    // real metrics even when no text-measure target is installed. A
    // changed measurement means the preferred size just moved — flag a
    // relayout so the box model sees the honest extents on the next pass.
    const Layout::Size measured = renderer.MeasureText(display_text, style);
    if (!measured_valid_ || measured.width != measured_.width ||
        measured.height != measured_.height) {
        measured_ = measured;
        measured_valid_ = true;
        RequestLayout();
    }
    const Layout::Rect rect =
        CenteredTextRect(renderer, display_text, style, 0.0f);
    // DrawText wraps word-broken text — a label squeezed under its
    // measured width would break mid-word onto a second (clipped)
    // line. Labels are single-line by contract: ellipsize instead.
    const std::string drawn =
        EllipsizeText(renderer, display_text, style, rect.width);
    Layout::Rect aligned = rect;
    if (text_align != 0 && !drawn.empty()) {
        // Horizontal alignment inside the widget box: shift the draw
        // origin by the slack between the box and the drawn text.
        const float slack =
            rect.width - renderer.MeasureText(drawn, style).width;
        if (slack > 0.0f) {
            aligned.x += text_align == 1 ? slack * 0.5f : slack;
        }
    }
    renderer.DrawText(drawn, aligned, style);
}

void Label::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool Label::HandleEvent(const Event&) {
    return false;
}

Rendering::TextStyle Label::MeasureStyle() const {
    // Same style Render() uses, minus the color (measurement is
    // color-independent). CachedLayoutTokens carries the theme's font
    // size once the widget has been through a themed Layout; before
    // that it is zero-initialized, so fall back to the stock 14px body
    // size (Theme::Provider's default tokens) rather than measure a
    // 0pt font.
    float size = CachedLayoutTokens().font_body;
    // Measurement must agree with Render — an explicit CSS font-size
    // changes the honest extents, not just the paint.
    std::string family;
    int weight = 400;
    if (const auto computed = GetComputedStyle()) {
        const auto css = CSS::ReadCssVisuals(*computed);
        if (css.font_size) size = *css.font_size;
        if (css.font_family) family = *css.font_family;
        if (css.font_weight) weight = *css.font_weight;
    }
    Rendering::TextStyle style{
        Theme::Color{},
        size > 0.0f ? size : 14.0f,
        weight
    };
    // Measurement must use the same face as Render — family metrics
    // differ (wider/narrower), so a CSS font-family changes extents.
    style.family = family;
    return style;
}

Layout::Size Label::Measure(std::string_view text) const {
    if (const auto* target = GetTextMeasureTarget(); target != nullptr) {
        return target->MeasureText(text, MeasureStyle());
    }
    if (measured_valid_ && text == text_) {
        return measured_;
    }
    return {
        static_cast<float>(Utf8Length(text)) * kEstimatedCharWidth,
        kEstimatedLineHeight
    };
}

Layout::Size Label::GetMinSize() const {
    // A squeezed label draws "…" (see Render), so the honest minimum is
    // one ellipsis glyph wide by one line tall — never {0,0}, which lied
    // to flex layouts into assigning zero extent.
    const Layout::Size ellipsis = Measure(kEllipsis);
    const float height = std::max(
        ellipsis.height,
        text_.empty() ? 0.0f : Measure(text_).height);
    return {ellipsis.width, height};
}

Layout::Size Label::GetPreferredSize() const {
    return Measure(text_);
}

bool Label::IsDisplayTextClipped() const {
    // Half-pixel slack absorbs measurement rounding on boundary widths.
    return Measure(text_).width > GetBounds().width + 0.5f;
}

Layout::Size Label::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
