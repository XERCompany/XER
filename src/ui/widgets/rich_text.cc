#include "rich_text.h"

#include <algorithm>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {

constexpr float kLineHeight = 20.0f;
constexpr float kParagraphGap = 10.0f;

} // namespace

RichText::RichText(std::string markdown) {
    SetMarkdown(std::move(markdown));
}

void RichText::SetMarkdown(std::string markdown) {
    markdown_ = std::move(markdown);
    blocks_ = Parse(markdown_);
}

void RichText::SetOnLinkActivated(std::function<void(const std::string&)> callback) {
    on_link_ = std::move(callback);
}

std::vector<RichText::Block> RichText::Parse(const std::string& markdown) {
    std::vector<Block> blocks;
    size_t pos = 0;
    // Block splitting: line by line, headings and list items are
    // line-level; everything else joins into paragraphs.
    while (pos <= markdown.size()) {
        const size_t eol = markdown.find('\n', pos);
        const std::string line = markdown.substr(
            pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = (eol == std::string::npos) ? markdown.size() + 1 : eol + 1;
        if (line.empty()) {
            continue;
        }

        Block block;
        std::string text = line;
        if (line[0] == '#') {
            size_t hashes = 0;
            while (hashes < line.size() && line[hashes] == '#') ++hashes;
            if (hashes < line.size() && line[hashes] == ' ') {
                block.heading_level = static_cast<int>(std::min<size_t>(hashes, 4));
                text = line.substr(hashes + 1);
            }
        } else if (line.size() > 2 && line[0] == '-' && line[1] == ' ') {
            block.list_item = true;
            text = line.substr(2);
        }

        // Inline scan: one pass, no nesting. Delimiters close at the
        // next matching delimiter or end of line.
        Span current;
        auto flush = [&]() {
            if (!current.text.empty()) {
                block.spans.push_back(current);
                current = Span{};
            }
        };
        for (size_t i = 0; i < text.size();) {
            if (text.compare(i, 2, "**") == 0) {
                const size_t close = text.find("**", i + 2);
                if (close != std::string::npos) {
                    flush();
                    Span span;
                    span.text = text.substr(i + 2, close - i - 2);
                    span.bold = true;
                    block.spans.push_back(span);
                    i = close + 2;
                    continue;
                }
            }
            if (text[i] == '*') {
                const size_t close = text.find('*', i + 1);
                if (close != std::string::npos && close > i + 1) {
                    flush();
                    Span span;
                    span.text = text.substr(i + 1, close - i - 1);
                    span.italic = true;
                    block.spans.push_back(span);
                    i = close + 1;
                    continue;
                }
            }
            if (text[i] == '`') {
                const size_t close = text.find('`', i + 1);
                if (close != std::string::npos) {
                    flush();
                    Span span;
                    span.text = text.substr(i + 1, close - i - 1);
                    span.code = true;
                    block.spans.push_back(span);
                    i = close + 1;
                    continue;
                }
            }
            if (text[i] == '[') {
                const size_t mid = text.find("](", i);
                const size_t close = mid == std::string::npos
                    ? std::string::npos : text.find(')', mid);
                if (mid != std::string::npos && close != std::string::npos) {
                    flush();
                    Span span;
                    span.text = text.substr(i + 1, mid - i - 1);
                    span.link = text.substr(mid + 2, close - mid - 2);
                    block.spans.push_back(span);
                    i = close + 1;
                    continue;
                }
            }
            current.text += text[i];
            ++i;
        }
        flush();
        if (!block.spans.empty()) {
            blocks.push_back(std::move(block));
        }
        if (pos > markdown.size()) break;
    }
    return blocks;
}

void RichText::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    float y = b.y + 4.0f;

    for (const auto& block : blocks_) {
        Rendering::TextStyle style;
        style.color = tokens.foreground;
        style.size = 13.5f;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &style);
        float line_height = kLineHeight;
        if (block.heading_level > 0) {
            style.weight = 600;
            // Heading scale follows the classic 1.25 ratio, capped.
            style.size = 18.0f - block.heading_level * 1.5f + 6.0f;
            line_height = style.size * 1.5f;
        }

        // Word-wrap at span granularity: split spans into word tokens,
        // then reassemble lines by measured width. Links and code keep
        // their styling through the wrap.
        struct Token {
            std::string word;
            const Span* span;
        };
        std::vector<Token> tokens_flat;
        for (const auto& span : block.spans) {
            std::string rest = span.text;
            size_t p = 0;
            while (p < rest.size()) {
                const size_t space = rest.find(' ', p);
                Token tok;
                tok.span = &span;
                tok.word = rest.substr(p, space == std::string::npos
                                             ? std::string::npos : space - p);
                tokens_flat.push_back(tok);
                if (space == std::string::npos) break;
                p = space + 1;
            }
        }

        float x = b.x + (block.list_item ? 16.0f : 0.0f);
        const float max_x = b.Right() - 4.0f;
        if (block.list_item) {
            renderer.FillRect({b.x + 4.0f, y + line_height * 0.5f - 1.5f, 3.5f, 3.5f},
                              tokens.muted, 1.75f);
        }
        bool line_start = true;
        for (size_t ti = 0; ti < tokens_flat.size(); ++ti) {
            const Token& tok = tokens_flat[ti];
            Rendering::TextStyle ts = style;
            if (tok.span->bold) ts.weight = 700;
            if (tok.span->code) {
                ts.monospace = true;
                ts.color = tokens.accent;
            }
            if (!tok.span->link.empty()) {
                ts.color = tokens.accent;
            }
            const auto m = renderer.MeasureText(tok.word, ts);
            const float space_w = renderer.MeasureText(" ", ts).width;
            if (!line_start && x + m.width > max_x) {
                x = b.x + (block.list_item ? 16.0f : 0.0f);
                y += line_height;
                line_start = true;
            }
            if (!line_start) x += space_w;
            if (tok.span->code) {
                renderer.FillRect({x - 2.0f, y + 1.0f, m.width + 4.0f, line_height - 2.0f},
                                  tokens.surface, tokens.radius_small);
            }
            renderer.DrawText(tok.word, {x, y, m.width + 2.0f, line_height}, ts);
            x += m.width;
            line_start = false;
            // Trailing space handled implicitly by the space_w advance.
        }
        y += line_height + kParagraphGap * 0.5f +
             (block.heading_level > 0 ? kParagraphGap * 0.5f : 0.0f);
        if (y > b.Bottom()) break;
    }
}

} // namespace XER::UI::Widgets
