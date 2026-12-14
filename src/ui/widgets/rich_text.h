#pragma once

// Rich text renderer — markdown-lite rendering widget.
//
// Chat messages, log annotations, documentation panels and license
// screens all need formatted text, and plain DrawText only does single
// runs. The supported subset is deliberately the one users write by
// hand (CommonMark's flat core):
//
//   **bold**  *italic*  `code`  [links](url)  # headings  - lists
//
// Inline parsing is a single left-to-right scan; no nested emphasis
// inside emphasis (the reality of hand-written markup is that nested
// constructs are mistakes more often than intent). Blocks split on
// blank lines. Width-driven word wrap keeps reading measure correct
// at any widget width.

#include <functional>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

class RichText final : public Widget {
public:
    explicit RichText(std::string markdown = {});

    void SetMarkdown(std::string markdown);
    const std::string& GetMarkdown() const { return markdown_; }
    void SetOnLinkActivated(std::function<void(const std::string& url)> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override { SetBounds(bounds); }
    using Widget::Layout;
    bool HandleEvent(const Event&) override { return false; }

    Layout::Size GetMinSize() const override { return {80.0f, 24.0f}; }
    Layout::Size GetPreferredSize() const override { return {380.0f, 200.0f}; }
    Layout::Size GetMaxSize() const override { return {100000.0f, 100000.0f}; }

private:
    struct Span {
        std::string text;
        bool bold = false;
        bool italic = false;   // tracked for style even if the platform
                               // font renders it as oblique
        bool code = false;
        std::string link;      // empty = not a link
    };
    struct Block {
        int heading_level = 0; // 0 = paragraph
        bool list_item = false;
        std::vector<Span> spans;
    };

    static std::vector<Block> Parse(const std::string& markdown);

    std::string markdown_;
    std::vector<Block> blocks_;
    std::function<void(const std::string&)> on_link_;
};

} // namespace XER::UI::Widgets
