#include "dashboard.h"

#include "ui/rendering/image_fit.h"

#include <algorithm>
#include <cmath>

namespace XER::Security {
using UI::Layout::Rect;
using UI::Theme::Color;

Controls LayoutControls(float width, float height) {
    const float x = width - 276;
    Controls boxes;
    for (int i = Source; i <= Provider; ++i)
        boxes[i] = {x, 147.f + 72.f * i, 236, 36};
    boxes[Start] = {x, height - 84, 236, 44};
    boxes[ThemeMode] = {width - 131, 18, 107, 32};
    return boxes;
}

void Paint(UI::Rendering::Renderer& r, const MonitorView& v, float w, float h) {
    const auto& t = v.theme.GetTokens();
    const bool dark = v.theme.GetVariant() == UI::Theme::Variant::Dark;
    const Color teal = dark ? Color{0.27f, 0.90f, 0.74f} : Color{0.0f, 0.39f, 0.35f};
    const Color ink{0.035f, 0.065f, 0.075f};
    const Color white{0.95f, 0.97f, 1};
    const Color dim{0.65f, 0.71f, 0.76f};
    const Color warning = dark ? Color{1, 0.60f, 0.53f} : t.danger;
    const auto boxes = LayoutControls(w, h);
    const auto f = v.stats.latest;
    auto text = [&](std::string_view value, Rect rect, Color color, float size = 14,
                    int weight = 400, bool mono = false) {
        UI::Rendering::TextStyle style{};
        style.color = color;
        style.size = size;
        style.weight = weight;
        style.monospace = mono;
        style.ellipsis = style.nowrap = true;
        r.PushClip(rect);
        r.DrawText(value, rect, style);
        r.PopClip();
    };
    auto centered = [&](std::string_view value, Rect rect, Color color, float size, int weight) {
        UI::Rendering::TextStyle style{};
        style.size = size;
        style.weight = weight;
        style.nowrap = true;
        const auto extent = r.MeasureText(value, style);
        const float pad = std::max(0.f, (rect.width - extent.width) / 2);
        text(value, {rect.x + pad, rect.y + std::max(0.f, (rect.height - extent.height) / 2),
                     rect.width - pad, rect.height}, color, size, weight);
    };
    r.BeginFrame({0, 0, w, h});
    r.FillRect({0, 0, w, h}, t.background, 0);
    r.FillRect({0, 0, w, 68}, t.panel, 0);
    r.DrawLine({0, 67}, {w, 67}, t.border, 1);
    // A viewfinder around a single lens.
    r.StrokeRect({25, 20, 30, 28}, teal, 2, 8);
    r.StrokeRect({34, 28, 12, 12}, teal, 2, 6);
    r.FillRect({46, 24, 4, 4}, teal, 2);
    text("AI Security", {68, 19, 135, 32}, t.foreground, 21, 650);
    text("XER  /  MVE", {207, 26, 126, 23}, t.muted, 12, 600, true);
    text("Local processing", {w - 268, 25, 132, 23}, t.muted, 13);

    const Rect panel{w - 296, 88, 276, h - 108};
    r.FillRect(panel, t.surface, t.radius_large);
    r.StrokeRect(panel, t.border, 1, t.radius_large);
    const std::array<std::string, 4> names{"Camera source", "Object detector", "NSFW filter", "AI provider"};
    const std::array<std::string, 4> values{v.source, v.detector, v.filter, v.provider};
    for (int i = 0; i < Count; ++i) {
        const auto b = boxes[i];
        const bool hover = v.hover == i && v.Enabled(i);
        if (i == Start) {
            const Color fill = v.running ? t.danger : teal;
            r.FillRect(b, hover ? Color{fill.r, fill.g, fill.b, 0.84f} : fill, t.radius_medium);
            centered(v.stopping ? "Stopping..." : v.running ? "Stop monitoring" : "Start monitoring",
                     b, v.running || !dark ? white : ink, 15, 600);
        } else {
            r.FillRect(b, hover ? t.hover : t.input, t.radius_small);
            r.StrokeRect(b, hover ? teal : t.border, 1, t.radius_small);
            if (i == ThemeMode) {
                centered(dark ? "Light mode" : "Dark mode", b, t.foreground, 13, 500);
            } else {
                text(names[i], {b.x, b.y - 25, b.width, 22}, t.muted, 13, 500);
                text(values[i], {b.x + 11, b.y + 8, b.width - 41, 22}, t.foreground, 14);
                const float x = b.Right() - 17, y = b.y + 18;
                if (v.Enabled(i)) {
                    r.DrawLine({x - 4, y - 2}, {x, y + 2}, t.muted, 1.5f);
                    r.DrawLine({x, y + 2}, {x + 4, y - 2}, t.muted, 1.5f);
                }
            }
        }
        if (v.focus == i && v.Enabled(i))
            r.StrokeRect({b.x - 3, b.y - 3, b.width + 6, b.height + 6}, t.ring, 2, 9);
    }
    if (h >= 570)
        text(v.running ? "Stop to change settings" : "Models are optional",
             {panel.x + 20, 428, 238, 24}, t.muted, 13);
    const Rect preview{20, 88, w - 336, h - 256};
    r.FillRect(preview, ink, 10);
    const bool has_image = f && f->image.Valid() && f->image.pixels.size() == v.bgra.size();
    if (has_image) {
        const float iw = float(f->image.width), ih = float(f->image.height);
        const auto dest = UI::Rendering::FitImage({iw, ih}, preview, 2).destination;
        r.DrawVideoPixels(v.bgra.data(), 1, f->image.width, f->image.height, dest, 1, 8);
        r.PushClip(dest);
        const Color mint{0.25f, 1, 0.76f};
        for (const auto& obj : f->objects) {
            const auto x = [&](float u) { return dest.x + u * dest.width / iw; };
            const auto y = [&](float u) { return dest.y + u * dest.height / ih; };
            Rect box{x(obj.x0), y(obj.y0), x(obj.x1) - x(obj.x0), y(obj.y1) - y(obj.y0)};
            r.StrokeRect(box, mint, 2, 3);
            Rect tag{std::clamp(box.x, dest.x, std::max(dest.x, dest.Right() - 144)),
                     std::max(dest.y, box.y - 23), 144, 23};
            r.FillRect(tag, mint, 3);
            text(obj.label + " #" + std::to_string(obj.track_id) + "  " +
                 std::to_string(int(100 * obj.confidence)) + "%", {tag.x + 6, tag.y + 2, 134, 20}, ink, 13, 600);
        }
        r.PopClip();
    } else {
        // No camera frame, no retained video surface in the preview.
        r.FreeResource(1);
        const float cx = preview.x + preview.width / 2, cy = preview.y + preview.height / 2;
        r.PushClip(preview);
        for (float x = cx - 16; x > preview.x; x -= 32)
            r.DrawLine({x, preview.y}, {x, preview.Bottom()}, {1, 1, 1, 0.035f}, 1);
        for (float x = cx + 16; x < preview.Right(); x += 32)
            r.DrawLine({x, preview.y}, {x, preview.Bottom()}, {1, 1, 1, 0.035f}, 1);
        for (float y = preview.y + 32; y < preview.Bottom(); y += 32)
            r.DrawLine({preview.x, y}, {preview.Right(), y}, {1, 1, 1, 0.035f}, 1);
        r.PopClip();
        r.StrokeRect({cx - 27, cy - 63, 54, 42}, dim, 2, 10);
        r.StrokeRect({cx - 10, cy - 52, 20, 20}, dim, 2, 10);
        const bool blocked = f && f->moderation && !f->moderation->allowed && f->error.empty();
        centered(blocked ? "Frame hidden" : v.running ? "Waiting for video" : "Camera offline",
                 {preview.x, cy - 9, preview.width, 36}, white, 21, 600);
        centered(blocked ? "The NSFW filter blocked this frame" :
                 v.running ? "Only processed frames appear here" : "Select a source and start monitoring",
                 {preview.x, cy + 28, preview.width, 24}, dim, 14, 400);
    }
    r.FillRect({34, 102, 106, 28}, {0.02f, 0.04f, 0.05f, 0.93f}, 6);
    const bool live = has_image && v.running && !v.stopping;
    r.FillRect({46, 112, 8, 8}, live ? Color{0.27f, 0.90f, 0.74f} : dim, 4);
    text(live ? "LIVE" : v.running ? "PENDING" : "OFFLINE", {62, 107, 74, 21}, white, 13, 600, true);

    const float y = preview.Bottom() + 16;
    const float cell = preview.width / 4;
    const std::array<std::string, 4> counters{
        std::to_string(v.stats.processed), std::to_string(v.stats.dropped),
        std::to_string(v.stats.blocked), f ? std::to_string(std::lround(f->processing_ms)) + " ms" : "--"};
    const char* titles[] = {"Analyzed", "Skipped", "Hidden", "Analysis time"};
    for (int i = 0; i < 4; ++i) {
        const float x = preview.x + cell * i;
        text(titles[i], {x, y, cell - 4, 22}, t.muted, 13);
        text(counters[i], {x, y + 23, cell - 4, 32}, t.foreground, 21, 600, true);
    }
    r.DrawLine({20, y + 64}, {preview.Right(), y + 64}, t.border, 1);
    const std::string status = !v.message.empty() ? v.message :
        f && !f->error.empty() ? f->error : v.running ?
        (f && f->motion ? "Motion detected" : "Monitoring") : "Ready";
    text(status, {20, y + 77, preview.width, 24},
         !v.message.empty() || (f && !f->error.empty()) ? warning : teal, 14, 600);
    text("Local preview only. No recording or uploads.", {20, y + 102, preview.width, 23}, t.muted, 13);
    r.EndFrame();
}

}  // namespace XER::Security
