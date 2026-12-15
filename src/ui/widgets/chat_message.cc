#include "chat_message.h"
#include "style/style_values.h"

#include <algorithm>
#include <sstream>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {

constexpr float kPadX = 12.0f;
constexpr float kPadY = 8.0f;
constexpr float kLineHeight = 20.0f;
// Bubbles cap at a fraction of the row width — a full-width bubble reads
// as a banner, not a message.
constexpr float kMaxBubbleFraction = 0.78f;

} // namespace

ChatMessage::ChatMessage(std::string text, Role role)
    : text_(std::move(text)), role_(role) {}

void ChatMessage::SetText(std::string text) {
    text_ = std::move(text);
}

std::vector<std::string> ChatMessage::WrapLines(
    Rendering::Renderer& renderer, float max_width,
    const Rendering::TextStyle& style) const {
    std::vector<std::string> lines;
    std::istringstream stream(text_);
    std::string word;
    std::string current;
    while (stream >> word) {
        const std::string candidate =
            current.empty() ? word : current + ' ' + word;
        if (!current.empty() &&
            renderer.MeasureText(candidate, style).width > max_width) {
            lines.push_back(current);
            current = word;
        } else {
            current = candidate;
        }
    }
    if (!current.empty()) {
        lines.push_back(current);
    }
    if (lines.empty()) {
        lines.push_back({});
    }
    return lines;
}

void ChatMessage::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    Rendering::TextStyle style;
    style.size = 13.5f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &style);

    const float max_text_width = b.width * kMaxBubbleFraction - 2.0f * kPadX;
    const auto lines = WrapLines(renderer, max_text_width, style);

    float widest = 0.0f;
    for (const auto& line : lines) {
        widest = std::max(widest, renderer.MeasureText(line, style).width);
    }
    const float bubble_width = widest + 2.0f * kPadX;
    const float bubble_height =
        static_cast<float>(lines.size()) * kLineHeight + 2.0f * kPadY;

    Layout::Rect bubble{};
    bubble.y = b.y;
    bubble.width = bubble_width;
    bubble.height = bubble_height;

    Theme::Color fill;
    switch (role_) {
        case Role::User:
            fill = tokens.accent;
            fill.a = 0.22f;
            bubble.x = b.Right() - bubble_width;
            style.color = tokens.foreground;
            break;
        case Role::Assistant:
            fill = tokens.surface;
            bubble.x = b.x;
            style.color = tokens.foreground;
            break;
        case Role::System:
            fill = tokens.muted;
            fill.a = 0.4f;
            bubble.x = b.x + (b.width - bubble_width) * 0.5f;
            style.color = tokens.muted;
            break;
    }
    renderer.FillRect(bubble, fill, tokens.radius_large);

    float ly = bubble.y + kPadY;
    for (const auto& line : lines) {
        renderer.DrawText(line,
                          {bubble.x + kPadX, ly,
                           bubble.width - 2.0f * kPadX, kLineHeight},
                          style);
        ly += kLineHeight;
    }
}

} // namespace XER::UI::Widgets
