#ifndef XER_UI_WIDGETS_STEP_SEQUENCER_H
#define XER_UI_WIDGETS_STEP_SEQUENCER_H

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Step sequencer grid — the TR-808-style pattern matrix (audio-ui
// Sequencer model): rows are notes/voices, columns are time steps.
// Click toggles a cell; drag paints in the first-toggled state
// (draw or erase sweeps); the playhead column highlights during
// playback.
//
// Velocity is fixed in the base widget — accenting belongs in a
// velocity-lane extension, matching how the classic hardware works.
class StepSequencer final : public Widget {
public:
    static std::shared_ptr<StepSequencer> Create();

    void Resize(int rows, int steps);
    int GetRows() const { return rows_; }
    int GetSteps() const { return steps_; }

    void SetCell(int row, int step, bool on);
    bool GetCell(int row, int step) const;
    void Clear();

    // Row labels (voice names) rendered in the left gutter.
    void SetRowLabel(int row, std::string label);

    // Playhead — external transport drives this.
    void SetPlayheadStep(int step);  // -1 = stopped

    void SetOnPatternChange(std::function<void(int row, int step, bool on)> callback);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    void Tick(double dt_seconds) override;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

    std::string GetDebugText() const override;

private:
    StepSequencer();

    int rows_ = 4;
    int steps_ = 16;
    std::vector<uint8_t> cells_;         // row-major
    std::vector<std::string> row_labels_;
    int playhead_step_ = -1;

    bool dragging_ = false;
    bool paint_state_ = false;           // what the drag paints

    Layout::Rect bounds_{};
    std::function<void(int, int, bool)> on_change_;

    Layout::Rect GridRect() const;
    bool CellAt(const Layout::Point& pos, int& row, int& step) const;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_STEP_SEQUENCER_H
