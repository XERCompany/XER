#ifndef XER_UI_WIDGETS_TRANSFER_LIST_H
#define XER_UI_WIDGETS_TRANSFER_LIST_H

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Transfer list — the dual-listbox: two columns of items with move
// buttons between them. Items are selected in either list and moved
// with the center arrows; double-click moves immediately. Keyboard:
// arrows navigate the focused list, Space toggles selection, Enter on
// a center button activates it — Ctrl+Left/Right move the selection
// directly. Used for "pick frameworks/roles/targets" flows where the
// split between available and chosen IS the information.
class TransferList final : public Widget {
public:
    static std::shared_ptr<TransferList> Create();

    void SetAvailable(std::vector<std::string> items);
    void SetChosen(std::vector<std::string> items);
    const std::vector<std::string>& GetAvailable() const { return available_; }
    const std::vector<std::string>& GetChosen() const { return chosen_; }
    void SetTitles(std::string available_title, std::string chosen_title);
    void SetOnChange(std::function<void()> cb);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    TransferList();

    // side: 0 = available, 1 = chosen.
    Layout::Rect ListRect(int side) const;
    Layout::Rect ButtonRect(bool move_right) const;
    void MoveSelected(bool to_chosen);
    void MoveAll(bool to_chosen);
    std::vector<std::string>& Items(int side);
    const std::vector<std::string>& Items(int side) const;

    std::vector<std::string> available_;
    std::vector<std::string> chosen_;
    std::string available_title_ = "Available";
    std::string chosen_title_ = "Chosen";
    // Selection lives per-side as index sets; focus tracks which list
    // the keyboard is driving.
    std::vector<bool> sel_available_;
    std::vector<bool> sel_chosen_;
    int focused_side_ = 0;
    int cursor_ = 0;  // cursor row within the focused list
    float scroll_[2] = {0.0f, 0.0f};
    int hovered_row_ = -1;
    int hovered_side_ = -1;
    int pressed_button_ = -1;  // 0 → right, 1 → left, 2 all-right, 3 all-left
    std::chrono::steady_clock::time_point last_click_time_{};
    int last_click_side_ = -1;
    int last_click_row_ = -1;
    std::function<void()> on_change_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_TRANSFER_LIST_H
