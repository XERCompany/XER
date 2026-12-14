#pragma once

// Data grid — virtualized table for large datasets.
//
// The enterprise workhorse the widget kit was missing: rows in the
// tens of thousands must render at constant cost, so the grid measures
// nothing outside the viewport — a fixed row height makes scroll
// position arithmetic exact and the visible window the only work per
// frame. Features deliberately scoped to the honest core:
//
//   - virtualized rows (only viewport rows render)
//   - column headers with click-to-sort (asc/desc/none cycle)
//   - row selection (single, click) with accent highlight
//   - per-cell text, numeric-aware sorting
//
// Cell editing is intentionally absent: editing is a per-column-type
// concern that belongs in a delegate layer, not in the grid core.

#include <functional>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

class DataGrid final : public Widget {
public:
    struct Column {
        std::string title;
        float width_fraction = 1.0f;  // relative share of the width
        bool numeric = false;         // numeric-aware sort ordering
    };

    DataGrid();

    void SetColumns(std::vector<Column> columns);
    // Rows replace the dataset; each row must match column count.
    void SetRows(std::vector<std::vector<std::string>> rows);
    size_t RowCount() const { return rows_.size(); }

    void SetOnRowActivated(std::function<void(size_t row)> callback);
    int SelectedRow() const { return selected_row_; }

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override { SetBounds(bounds); }
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;
    void Tick(double dt_seconds) override;

    Layout::Size GetMinSize() const override { return {200.0f, 120.0f}; }
    Layout::Size GetPreferredSize() const override { return {560.0f, 320.0f}; }
    Layout::Size GetMaxSize() const override { return {100000.0f, 100000.0f}; }

private:
    std::vector<Column> columns_;
    std::vector<std::vector<std::string>> rows_;
    // Sort: column index or -1, plus direction; the order permutation
    // indirection keeps the source rows untouched.
    int sort_column_ = -1;
    bool sort_ascending_ = true;
    std::vector<size_t> order_;
    float scroll_ = 0.0f;         // in rows
    int selected_row_ = -1;
    int hovered_row_ = -1;
    std::function<void(size_t)> on_activate_;

    void RebuildOrder();
    float RowHeight() const { return 28.0f; }
    float HeaderHeight() const { return 32.0f; }
    std::vector<float> ColumnWidths(float total) const;
};

} // namespace XER::UI::Widgets
