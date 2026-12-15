#include "command.h"
#include "style/style_values.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <utility>

#include "rendering/renderer.h"
#include "theme/tokens.h"
#include "widget_tree.h"

namespace XER::UI::Widgets {

std::shared_ptr<Command> Command::Create(std::string placeholder) {
    return std::shared_ptr<Command>(new Command(std::move(placeholder)));
}

Command::Command(std::string placeholder)
    : placeholder_(std::move(placeholder)) {
    SetFocusable(true);
    open_t_.Set(1.0f, 0.14f);
}

void Command::SetItems(std::vector<Item> items) {
    items_ = std::move(items);
    highlight_ = 0;
    Invalidate();
}

void Command::SetPlaceholder(std::string placeholder) {
    placeholder_ = std::move(placeholder);
    Invalidate();
}

void Command::Open() {
    if (open_) return;
    open_ = true;
    query_.clear();
    highlight_ = 0;
    scroll_ = 0.0f;
    open_t_.Set(0.0f, 0.0f);
    open_t_.Set(1.0f, 0.14f);
    if (on_open_change_) on_open_change_(true);
    Invalidate();
}

void Command::Close() {
    pages_.clear();
    if (!open_) return;
    open_ = false;
    if (on_open_change_) on_open_change_(false);
    if (GetTree() != nullptr) HideOverlay();
}

void Command::SetOnOpenChange(std::function<void(bool)> cb) {
    on_open_change_ = std::move(cb);
}

namespace {
// Fuzzy subsequence score — the command-palette matching research
// consensus: substring matches are the strongest signal, but users
// type abbreviations under pressure ("stpr" for "Set priority"), so
// subsequence matching must forgive gaps. Scoring rewards: exact
// substring (strongly), word-start matches (camelCase/space/punct
// boundaries), consecutive runs; penalizes gaps and leading junk.
// Returns a negative score when the query is not a subsequence.
int FuzzyScore(const std::string& pattern, const std::string& text) {
    if (pattern.empty()) return 0;
    auto lower = [](std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(c));
        return s;
    };
    const std::string p = lower(pattern);
    const std::string t = lower(text);
    // Exact substring — dominant signal, position-weighted.
    const size_t sub = t.find(p);
    if (sub != std::string::npos) {
        return 1000 - static_cast<int>(sub) * 4 -
               static_cast<int>(t.size() - p.size());
    }
    int score = 0;
    size_t ti = 0;
    int consecutive = 0;
    bool first = true;
    for (const char pc : p) {
        size_t found = std::string::npos;
        for (size_t k = ti; k < t.size(); ++k) {
            if (t[k] == pc) { found = k; break; }
        }
        if (found == std::string::npos) return -1;
        // Word-boundary bonus: after space/punct or a camelCase hump.
        const bool boundary = found == 0 ||
            text[found - 1] == ' ' || text[found - 1] == '_' ||
            text[found - 1] == '-' || text[found - 1] == '/' ||
            (std::islower(static_cast<unsigned char>(text[found - 1])) &&
             std::isupper(static_cast<unsigned char>(text[found])));
        score += boundary ? 24 : 4;
        consecutive = (found == ti && !first) ? consecutive + 1 : 1;
        score += consecutive * 6;
        score -= static_cast<int>(found - ti);  // gap penalty
        ti = found + 1;
        first = false;
    }
    score -= static_cast<int>(t.size() - p.size());
    return score;
}
} // namespace

const std::vector<Command::Item>& Command::CurrentItems() const {
    return pages_.empty() ? items_ : *pages_.back().items;
}

std::vector<int> Command::Filtered() const {
    const auto& items = CurrentItems();
    if (query_.empty()) {
        // Empty query: MRU-first ordering — the research consensus is
        // recents answer the most common query without typing. Items
        // never reordered otherwise: spatial memory depends on the
        // stable input order within the non-recent tail.
        std::vector<int> out;
        std::vector<bool> mru(items.size(), false);
        for (const size_t idx : recent_) {
            if (idx < items.size() && items[idx].enabled && !mru[idx]) {
                mru[idx] = true;
                out.push_back(static_cast<int>(idx));
            }
        }
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].enabled && !mru[i]) {
                out.push_back(static_cast<int>(i));
            }
        }
        return out;
    }
    struct Scored { int index; int score; };
    std::vector<Scored> scored;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].enabled) continue;
        const int s = FuzzyScore(query_, items[i].label);
        if (s >= 0) scored.push_back({static_cast<int>(i), s});
    }
    // Stable sort: ties keep input order — groups must never reorder
    // between keystrokes (spatial memory is what makes the list
    // mouse-free usable).
    std::stable_sort(scored.begin(), scored.end(),
                     [](const Scored& a, const Scored& b) {
                         return a.score > b.score;
                     });
    std::vector<int> out;
    out.reserve(scored.size());
    for (const auto& s : scored) out.push_back(s.index);
    return out;
}

void Command::Execute(int filtered_idx) {
    const auto f = Filtered();
    if (filtered_idx < 0 || filtered_idx >= static_cast<int>(f.size()))
        return;
    const size_t item_idx = static_cast<size_t>(f[filtered_idx]);
    const auto& items = CurrentItems();

    // Items with children open a nested page instead of running —
    // the cmdk pages pattern: "Change theme…" drills into the theme
    // choices, and the breadcrumb trail says where you are.
    if (!items[item_idx].children.empty()) {
        pages_.push_back({&items[item_idx].children, items[item_idx].label});
        query_.clear();
        highlight_ = 0;
        scroll_ = 0.0f;
        Invalidate();
        return;
    }

    auto action = items[item_idx].action;
    // MRU only tracked at the root level — pages are transient.
    if (pages_.empty()) {
        recent_.erase(std::remove(recent_.begin(), recent_.end(), item_idx),
                      recent_.end());
        recent_.insert(recent_.begin(), item_idx);
        if (recent_.size() > 8) recent_.pop_back();
    }
    Close();
    if (action) action();
}

Layout::Rect Command::PanelRect(const Layout::Rect& b) const {
    const float w = std::min(560.0f, b.width - 80.0f);
    const float h = std::min(420.0f, b.height - 120.0f);
    return {b.x + (b.width - w) * 0.5f, b.y + (b.height - h) * 0.35f, w, h};
}

Layout::Rect Command::InputRect(const Layout::Rect& panel) const {
    return {panel.x + 12.0f, panel.y + 12.0f, panel.width - 24.0f, 34.0f};
}

Layout::Rect Command::ListRect(const Layout::Rect& panel) const {
    return {panel.x + 8.0f, panel.y + 54.0f, panel.width - 16.0f,
            panel.height - 62.0f};
}

void Command::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

void Command::Render(Rendering::Renderer& renderer,
                     const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f || b.height <= 0.0f) return;
    const float t = open_t_.Value();

    // Dimmed backdrop.
    Theme::Color dim = tokens.background;
    dim.a = dim.a * 0.5f * t;
    renderer.FillRect(b, dim, 0.0f);

    const auto panel = PanelRect(b);
    const float scale = 0.96f + 0.04f * t;
    const float pw = panel.width * scale;
    const float ph = panel.height * scale;
    Layout::Rect p{panel.x + (panel.width - pw) * 0.5f,
                   panel.y + (panel.height - ph) * 0.5f, pw, ph};

    renderer.FillRect(p, tokens.surface, tokens.radius_large);
    renderer.StrokeRect(p, tokens.border, 1.0f, tokens.radius_large);

    // Input row (recessed field inside the raised panel).
    const auto ir = InputRect(p);
    renderer.FillRect(ir, tokens.input, tokens.radius_medium);
    const std::string shown =
        query_.empty() ? placeholder_ : query_;
    const Theme::Color qc = query_.empty() ? tokens.muted : tokens.foreground;
    Rendering::TextStyle qstyle{qc, tokens.font_body, 400};
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &qstyle);
    const auto q_sample = shown.empty()
        ? std::string_view("Ag") : std::string_view(shown);
    const float qh = renderer.MeasureText(q_sample, qstyle).height;
    Layout::Rect qr{ir.x + 10.0f,
                    ir.y + std::max(0.0f, (ir.height - qh) * 0.5f),
                    ir.width - 20.0f, qh + 1.0f};
    renderer.DrawText(shown, qr, qstyle);

    // Breadcrumb trail while inside a page: "root / Change theme" —
    // the user always knows where they are and how deep.
    if (!pages_.empty()) {
        std::string trail;
        for (const auto& page : pages_) {
            if (!trail.empty()) trail += " / ";
            trail += page.label;
        }
        Rendering::TextStyle bs{tokens.muted, tokens.font_small, 500};
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &bs);
        const float bh = renderer.MeasureText(trail, bs).height;
        Layout::Rect br{ir.x + 2.0f, ir.Bottom() + 4.0f, ir.width - 4.0f,
                        bh + 1.0f};
        // Home chevron before the trail — the way back to root.
        renderer.DrawText("⌂ " + trail, br, bs);
    }

    // Results.
    auto lr = ListRect(p);
    if (!pages_.empty()) {
        lr.y += 20.0f;
        lr.height = std::max(0.0f, lr.height - 20.0f);
    }
    const auto filtered = Filtered();
    const float item_h = 32.0f;
    renderer.PushClip(lr);
    for (size_t i = 0; i < filtered.size(); ++i) {
        const float iy = lr.y + item_h * i - scroll_;
        if (iy + item_h < lr.y || iy > lr.y + lr.height) continue;
        const bool hi = static_cast<int>(i) == highlight_;
        if (hi) {
            renderer.FillRect({lr.x + 4.0f, iy, lr.width - 8.0f, item_h},
                              tokens.accent, tokens.radius_small);
        }
        const auto& item = CurrentItems()[filtered[i]];
        const Theme::Color tc =
            hi ? tokens.accent_foreground : tokens.foreground;
        Rendering::TextStyle ts{tc, tokens.font_small, 500};
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &ts);
        const auto i_sample = item.label.empty()
            ? std::string_view("Ag") : std::string_view(item.label);
        const float ith = renderer.MeasureText(i_sample, ts).height;
        const float ity =
            iy + std::max(0.0f, (item_h - ith) * 0.5f);
        Layout::Rect tr{lr.x + 14.0f, ity, lr.width - 120.0f, ith + 1.0f};
        renderer.DrawText(item.label, tr, ts);
        if (!item.hint.empty()) {
            Rendering::TextStyle hs{tokens.muted, tokens.font_small,
                                          400};
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &hs);
            Layout::Rect hr{lr.x + lr.width - 110.0f, ity,
                            100.0f, ith + 1.0f};
            renderer.DrawText(item.hint, hr, hs);
        }
        if (!item.children.empty()) {
            // Chevron at the right edge — the drill-down affordance.
            const float cx = lr.x + lr.width - 18.0f;
            const float cy = iy + item_h * 0.5f;
            const Theme::Color cc_col = hi ? tokens.accent_foreground
                                           : tokens.muted;
            renderer.DrawLine({cx - 2.5f, cy - 4.5f}, {cx + 2.5f, cy},
                              cc_col, 1.6f);
            renderer.DrawLine({cx + 2.5f, cy}, {cx - 2.5f, cy + 4.5f},
                              cc_col, 1.6f);
        }
    }
    renderer.PopClip();
}

void Command::Tick(double dt_seconds) {
    if (!IsEffectivelyVisible()) return;
    open_t_.Update(static_cast<float>(dt_seconds));
    if (open_t_.Active()) Invalidate();
}

bool Command::HandleEvent(const Event& event) {
    if (!open_) return false;
    const auto& p = event.position;
    const auto panel = PanelRect(GetBounds());
    const auto lr = ListRect(panel);
    const auto filtered = Filtered();
    const float item_h = 32.0f;

    switch (event.type) {
        case Event::Type::Click: {
            const bool in_panel =
                p.x >= panel.x && p.x < panel.x + panel.width &&
                p.y >= panel.y && p.y < panel.y + panel.height;
            if (!in_panel) {
                Close();
                return true;
            }
            if (p.y >= lr.y && p.y < lr.y + lr.height &&
                p.x >= lr.x && p.x < lr.x + lr.width) {
                const int idx = static_cast<int>(
                    std::floor((p.y - lr.y + scroll_) / item_h));
                if (idx >= 0 && idx < static_cast<int>(filtered.size())) {
                    Execute(idx);
                    return true;
                }
            }
            return true;
        }
        case Event::Type::KeyDown:
            switch (event.key) {
                case KeyCode::ArrowDown:
                    if (!filtered.empty()) {
                        highlight_ = (highlight_ + 1) %
                                     static_cast<int>(filtered.size());
                        Invalidate();
                    }
                    return true;
                case KeyCode::ArrowUp:
                    if (!filtered.empty()) {
                        highlight_ =
                            (highlight_ - 1 +
                             static_cast<int>(filtered.size())) %
                            static_cast<int>(filtered.size());
                        Invalidate();
                    }
                    return true;
                case KeyCode::Enter:
                    Execute(highlight_);
                    return true;
                case KeyCode::Escape:
                    if (!pages_.empty()) {
                        pages_.pop_back();
                        query_.clear();
                        highlight_ = 0;
                        scroll_ = 0.0f;
                        Invalidate();
                    } else {
                        Close();
                    }
                    return true;
                case KeyCode::Backspace:
                    if (!query_.empty()) {
                        query_.pop_back();
                        highlight_ = 0;
                        scroll_ = 0.0f;
                        Invalidate();
                    } else if (!pages_.empty()) {
                        // Backspace on an empty input steps back out of
                        // the page — the cmdk consensus.
                        pages_.pop_back();
                        highlight_ = 0;
                        scroll_ = 0.0f;
                        Invalidate();
                    }
                    return true;
                default:
                    return true;  // swallow other keys while palette open
            }
        case Event::Type::TextInput:
            if (!event.text.empty()) {
                query_ += event.text;
                highlight_ = 0;
                scroll_ = 0.0f;
                Invalidate();
            }
            return true;
        default:
            return true;  // modal: consume everything
    }
}

Layout::Size Command::GetMinSize() const {
    return {200.0f, 100.0f};
}

Layout::Size Command::GetPreferredSize() const {
    return {560.0f, 420.0f};
}

Layout::Size Command::GetMaxSize() const {
    return {100000.0f, 100000.0f};
}

} // namespace XER::UI::Widgets
