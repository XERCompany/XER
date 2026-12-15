#include "widgets/diff_viewer.h"

#include <algorithm>
#include <cmath>
#include <sstream>

#include "rendering/renderer.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kLineHeight = 17.0f;
constexpr float kPadX = 8.0f;
constexpr float kGutterWidth = 64.0f;  // two line-number columns
constexpr int kContextRun = 3;         // lines of context kept around changes
} // namespace

DiffViewer::DiffViewer() {
    SetFocusable(true);
}

std::shared_ptr<DiffViewer> DiffViewer::Create() {
    return std::shared_ptr<DiffViewer>(new DiffViewer());
}

static std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    return out;
}

void DiffViewer::SetTexts(const std::string& old_text,
                          const std::string& new_text) {
    old_text_ = old_text;
    new_text_ = new_text;
    Rebuild();
    Invalidate();
}

void DiffViewer::Rebuild() {
    rows_.clear();
    const auto a = SplitLines(old_text_);
    const auto b = SplitLines(new_text_);
    const int n = static_cast<int>(a.size());
    const int m = static_cast<int>(b.size());

    // LCS over lines with the classic DP table — fine for files up to
    // a few thousand lines, which is what a review view handles.
    if (n == 0 && m == 0) return;
    if (n * m > 4000000) {
        // Degenerate fallback for huge inputs: treat as wholesale
        // replace rather than quadratic diffing.
        int no = 1;
        for (const auto& line : a) {
            rows_.push_back({Kind::Removed, line, no++, 0, 0});
        }
        int nn = 1;
        for (const auto& line : b) {
            rows_.push_back({Kind::Added, line, 0, nn++, 0});
        }
        return;
    }
    std::vector<std::vector<int>> dp(n + 1, std::vector<int>(m + 1, 0));
    for (int i = n - 1; i >= 0; --i) {
        for (int j = m - 1; j >= 0; --j) {
            dp[i][j] = a[i] == b[j]
                ? dp[i + 1][j + 1] + 1
                : std::max(dp[i + 1][j], dp[i][j + 1]);
        }
    }

    std::vector<Row> linear;
    int i = 0, j = 0;
    while (i < n && j < m) {
        if (a[i] == b[j]) {
            linear.push_back({Kind::Context, a[i], i + 1, j + 1, 0});
            ++i;
            ++j;
        } else if (dp[i + 1][j] >= dp[i][j + 1]) {
            linear.push_back({Kind::Removed, a[i], i + 1, 0, 0});
            ++i;
        } else {
            linear.push_back({Kind::Added, b[j], 0, j + 1, 0});
            ++j;
        }
    }
    while (i < n) {
        linear.push_back({Kind::Removed, a[i], i + 1, 0, 0});
        ++i;
    }
    while (j < m) {
        linear.push_back({Kind::Added, b[j], 0, j + 1, 0});
        ++j;
    }

    // Fold long context runs into gap rows.
    int run_start = 0;
    for (std::size_t k = 0; k <= linear.size(); ++k) {
        const bool is_context =
            k < linear.size() && linear[k].kind == Kind::Context;
        if (is_context) continue;
        // Flush the context run [run_start, k).
        const int run_len = static_cast<int>(k) - run_start;
        if (run_len > 2 * kContextRun + 1) {
            for (int t = 0; t < kContextRun; ++t) {
                rows_.push_back(linear[run_start + t]);
            }
            Row gap;
            gap.kind = Kind::Gap;
            gap.gap_count = run_len - 2 * kContextRun;
            rows_.push_back(gap);
            for (int t = run_len - kContextRun; t < run_len; ++t) {
                rows_.push_back(linear[run_start + t]);
            }
        } else {
            for (int t = 0; t < run_len; ++t) {
                rows_.push_back(linear[run_start + t]);
            }
        }
        run_start = static_cast<int>(k) + 1;
    }
}

void DiffViewer::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool DiffViewer::HandleEvent(const Event& event) {
    if (event.type == Event::Type::MouseWheel) {
        const auto b = GetBounds();
        if (!b.Contains(event.position)) return false;
        const float visible = b.height / kLineHeight;
        const float max_scroll =
            std::max(0.0f, static_cast<float>(rows_.size()) - visible);
        scroll_ = std::clamp(scroll_ - event.wheel_delta / 120.0f * 3.0f,
                             0.0f, max_scroll);
        Invalidate();
        return true;
    }
    if (event.type == Event::Type::KeyDown) {
        const auto b = GetBounds();
        const float visible = b.height / kLineHeight;
        const float max_scroll =
            std::max(0.0f, static_cast<float>(rows_.size()) - visible);
        if (event.key == KeyCode::ArrowDown ||
            event.key == KeyCode::ArrowUp) {
            scroll_ = std::clamp(
                scroll_ + (event.key == KeyCode::ArrowDown ? 1.0f : -1.0f),
                0.0f, max_scroll);
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::PageDown || event.key == KeyCode::PageUp) {
            scroll_ = std::clamp(
                scroll_ + visible *
                    (event.key == KeyCode::PageDown ? 1.0f : -1.0f),
                0.0f, max_scroll);
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::Home) {
            scroll_ = 0.0f;
            Invalidate();
            return true;
        }
        if (event.key == KeyCode::End) {
            scroll_ = max_scroll;
            Invalidate();
            return true;
        }
    }
    return false;
}

void DiffViewer::Render(Rendering::Renderer& renderer,
                        const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    renderer.FillRect(b, tokens.surface, tokens.radius_small);
    renderer.StrokeRect(b, tokens.border, 1.0f, tokens.radius_small);
    renderer.PushClip(b);

    const int first = std::max(0, static_cast<int>(scroll_));
    const int visible_count =
        static_cast<int>(std::ceil(b.height / kLineHeight)) + 1;

    Rendering::TextStyle gutter_style;
    gutter_style.size = 10.0f;
    gutter_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &gutter_style);
    Rendering::TextStyle text_style;
    text_style.size = 11.5f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &text_style);
    Rendering::TextStyle sign_style;
    sign_style.size = 11.5f;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &sign_style);

    for (int r = 0; r < visible_count; ++r) {
        const int row_idx = first + r;
        if (row_idx >= static_cast<int>(rows_.size())) break;
        const auto& row = rows_[row_idx];
        const float ly = b.y + (static_cast<float>(r) -
                                (scroll_ - static_cast<float>(first))) *
                                   kLineHeight;
        const Layout::Rect line_rect{b.x, ly, b.width, kLineHeight};

        // Row tint by kind — deletions red, additions green, at the
        // low alphas every diff viewer converged on.
        char sign = ' ';
        if (row.kind == Kind::Added) {
            Theme::Color tint{0.2f, 0.7f, 0.35f, 0.12f};
            renderer.FillRect(line_rect, tint, 0.0f);
            sign = '+';
        } else if (row.kind == Kind::Removed) {
            Theme::Color tint{0.85f, 0.25f, 0.2f, 0.12f};
            renderer.FillRect(line_rect, tint, 0.0f);
            sign = '-';
        }

        if (row.kind == Kind::Gap) {
            std::string label =
                "… " + std::to_string(row.gap_count) + " unchanged lines";
            Rendering::TextStyle gs;
            gs.size = 10.5f;
            gs.color = tokens.muted;
            if (const auto xer_css_computed = GetComputedStyle())
                CSS::ApplyCssTextOverrides(*xer_css_computed, &gs);
            renderer.DrawText(label,
                              {b.x + kGutterWidth + 8.0f, ly + 1.0f,
                               b.width - kGutterWidth - 16.0f,
                               kLineHeight - 2.0f},
                              gs);
            continue;
        }

        // Gutters: old and new line numbers, blank on the side the
        // line doesn't exist in.
        char buf[12];
        if (row.old_no > 0) {
            std::snprintf(buf, sizeof(buf), "%d", row.old_no);
            renderer.DrawText(buf, {b.x + 2.0f, ly + 2.0f, 26.0f,
                                    kLineHeight - 2.0f},
                              gutter_style);
        }
        if (row.new_no > 0) {
            std::snprintf(buf, sizeof(buf), "%d", row.new_no);
            renderer.DrawText(buf, {b.x + 30.0f, ly + 2.0f, 26.0f,
                                    kLineHeight - 2.0f},
                              gutter_style);
        }

        sign_style.color = row.kind == Kind::Added
            ? Theme::Color{0.2f, 0.65f, 0.3f, 1.0f}
            : row.kind == Kind::Removed
                ? Theme::Color{0.8f, 0.25f, 0.2f, 1.0f}
                : tokens.muted;
        const char sign_str[2] = {sign, '\0'};
        renderer.DrawText(sign_str,
                          {b.x + kGutterWidth - 14.0f, ly + 1.0f, 12.0f,
                           kLineHeight - 2.0f},
                          sign_style);

        text_style.color = tokens.foreground;
        renderer.DrawText(row.text,
                          {b.x + kGutterWidth + kPadX, ly + 1.0f,
                           b.width - kGutterWidth - 2.0f * kPadX,
                           kLineHeight - 2.0f},
                          text_style);
    }
    renderer.PopClip();
}

Layout::Size DiffViewer::GetMinSize() const { return {240.0f, 100.0f}; }
Layout::Size DiffViewer::GetPreferredSize() const { return {560.0f, 340.0f}; }
Layout::Size DiffViewer::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
