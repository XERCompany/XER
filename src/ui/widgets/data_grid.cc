#include "data_grid.h"

#include <algorithm>
#include <cmath>

#include "rendering/renderer.h"
#include "widgets/text_truncation.h"
#include "style/style_values.h"

namespace XER::UI::Widgets {

DataGrid::DataGrid() {
    SetFocusable(true);
}

void DataGrid::SetColumns(std::vector<Column> columns) {
    columns_ = std::move(columns);
}

void DataGrid::SetRows(std::vector<std::vector<std::string>> rows) {
    rows_ = std::move(rows);
    RebuildOrder();
}

void DataGrid::SetOnRowActivated(std::function<void(size_t row)> callback) {
    on_activate_ = std::move(callback);
}

void DataGrid::RebuildOrder() {
    order_.resize(rows_.size());
    for (size_t i = 0; i < rows_.size(); ++i) {
        order_[i] = i;
    }
    if (sort_column_ >= 0 && sort_column_ < static_cast<int>(columns_.size())) {
        const size_t col = static_cast<size_t>(sort_column_);
        const bool numeric = columns_[col].numeric;
        const bool asc = sort_ascending_;
        // stable_sort: the pre-existing order is the tiebreak — chained
        // sorts (click col A then col B) keep A ordering inside equal Bs.
        std::stable_sort(order_.begin(), order_.end(),
                         [&](size_t a, size_t b) {
            const std::string& va = col < rows_[a].size() ? rows_[a][col] : rows_[a].back();
            const std::string& vb = col < rows_[b].size() ? rows_[b][col] : rows_[b].back();
            if (numeric) {
                // Lexical on digits fails for 9 vs 10 — the classic
                // grid sorting bug.
                try {
                    const double da = std::stod(va);
                    const double db = std::stod(vb);
                    return asc ? da < db : da > db;
                } catch (...) {
                    // Fall through to text compare on parse failure.
                }
            }
            return asc ? va < vb : va > vb;
        });
    }
}

std::vector<float> DataGrid::ColumnWidths(float total) const {
    std::vector<float> widths;
    float sum = 0.0f;
    for (const auto& c : columns_) sum += c.width_fraction;
    if (sum <= 0.0f) sum = 1.0f;
    for (const auto& c : columns_) {
        widths.push_back(total * c.width_fraction / sum);
    }
    return widths;
}

void DataGrid::Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    renderer.FillRect(b, tokens.surface, tokens.radius_small);

    const float hh = HeaderHeight();
    const float rh = RowHeight();
    const auto widths = ColumnWidths(b.width);

    renderer.FillRect({b.x, b.y, b.width, hh}, tokens.panel, 0.0f);
    renderer.DrawLine({b.x, b.y + hh}, {b.Right(), b.y + hh}, tokens.border, 1.0f);
    float x = b.x;
    Rendering::TextStyle header_style;
    header_style.color = tokens.muted;
    header_style.size = 12.0f;
    header_style.weight = 600;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &header_style);
    for (size_t c = 0; c < columns_.size(); ++c) {
        std::string title = columns_[c].title;
        if (static_cast<int>(c) == sort_column_) {
            title += sort_ascending_ ? " ^" : " v";
        }
        renderer.DrawText(TruncateMiddle(renderer, title, widths[c] - 12.0f, header_style),
                          {x + 6.0f, b.y + 7.0f, widths[c] - 12.0f, hh - 8.0f},
                          header_style);
        x += widths[c];
    }

    // Virtualized rows: exact window arithmetic from fixed row height.
    const float viewport = b.height - hh;
    const size_t first = static_cast<size_t>(std::max(0.0f, scroll_));
    const float frac = scroll_ - static_cast<float>(first);
    const size_t visible = static_cast<size_t>(viewport / rh) + 2;

    renderer.PushClip({b.x, b.y + hh, b.width, viewport});
    for (size_t v = 0; v < visible && first + v < order_.size(); ++v) {
        const size_t row_index = order_[first + v];
        const float ry = b.y + hh + (static_cast<float>(v) - frac) * rh;
        const bool sel = static_cast<int>(row_index) == selected_row_;
        const bool hov = static_cast<int>(row_index) == hovered_row_;
        if (sel) {
            Theme::Color fill = tokens.accent;
            fill.a = 0.18f;
            renderer.FillRect({b.x, ry, b.width, rh}, fill, 0.0f);
        } else if (hov) {
            renderer.FillRect({b.x, ry, b.width, rh}, tokens.hover, 0.0f);
        } else if ((first + v) % 2 == 1) {
            // Zebra striping: row parity is the cheapest horizontal
            // tracking aid across wide grids.
            Theme::Color zebra = tokens.muted;
            zebra.a = 0.05f;
            renderer.FillRect({b.x, ry, b.width, rh}, zebra, 0.0f);
        }

        Rendering::TextStyle cell_style;
        cell_style.color = tokens.foreground;
        cell_style.size = 13.0f;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &cell_style);
        float cx = b.x;
        const auto& row = rows_[row_index];
        for (size_t c = 0; c < columns_.size(); ++c) {
            const std::string& cell = c < row.size() ? row[c] : row.back();
            renderer.DrawText(
                TruncateMiddle(renderer, cell, widths[c] - 12.0f, cell_style),
                {cx + 6.0f, ry + 5.0f, widths[c] - 12.0f, rh - 6.0f},
                cell_style);
            cx += widths[c];
        }
    }
    renderer.PopClip();

    if (order_.empty()) {
        Rendering::TextStyle empty;
        empty.color = tokens.muted;
        empty.size = 13.0f;
        if (const auto xer_css_computed = GetComputedStyle())
            CSS::ApplyCssTextOverrides(*xer_css_computed, &empty);
        const auto m = renderer.MeasureText("No rows", empty);
        renderer.DrawText("No rows",
                          {b.x + (b.width - m.width) * 0.5f,
                           b.y + hh + 20.0f, m.width + 2.0f, m.height + 2.0f},
                          empty);
    }
}

bool DataGrid::HandleEvent(const Event& event) {
    const auto b = GetBounds();
    const float hh = HeaderHeight();
    const float rh = RowHeight();
    switch (event.type) {
        case Event::Type::MouseWheel: {
            const float max_scroll = std::max(
                0.0f, static_cast<float>(order_.size()) -
                      (b.height - hh) / rh);
            scroll_ = std::clamp(
                scroll_ - static_cast<float>(event.wheel_delta) / 120.0f * 3.0f,
                0.0f, max_scroll);
            return true;
        }
        case Event::Type::MouseMove:
            if (event.position.y > b.y + hh) {
                const float row_f = (event.position.y - b.y - hh) / rh + scroll_;
                hovered_row_ = row_f >= 0.0f && row_f < static_cast<float>(order_.size())
                    ? static_cast<int>(order_[static_cast<size_t>(row_f)])
                    : -1;
            } else {
                hovered_row_ = -1;
            }
            break;
        case Event::Type::Click: {
            if (event.position.y < b.y + hh) {
                const auto widths = ColumnWidths(b.width);
                float x = b.x;
                for (size_t c = 0; c < columns_.size(); ++c) {
                    if (event.position.x >= x && event.position.x < x + widths[c]) {
                        if (static_cast<int>(c) == sort_column_) {
                            if (sort_ascending_) {
                                sort_ascending_ = false;
                            } else {
                                sort_column_ = -1;
                            }
                        } else {
                            sort_column_ = static_cast<int>(c);
                            sort_ascending_ = true;
                        }
                        RebuildOrder();
                        return true;
                    }
                    x += widths[c];
                }
                return true;
            }
            const float row_f = (event.position.y - b.y - hh) / rh + scroll_;
            if (row_f >= 0.0f && row_f < static_cast<float>(order_.size())) {
                const int row = static_cast<int>(order_[static_cast<size_t>(row_f)]);
                if (row == selected_row_ && on_activate_) {
                    on_activate_(static_cast<size_t>(row));
                }
                selected_row_ = row;
                return true;
            }
            break;
        }
        default:
            break;
    }
    return false;
}

void DataGrid::Tick(double dt_seconds) {
    Widget::Tick(dt_seconds);
}

} // namespace XER::UI::Widgets
