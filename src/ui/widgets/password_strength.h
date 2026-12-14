#ifndef XER_UI_WIDGETS_PASSWORD_STRENGTH_H
#define XER_UI_WIDGETS_PASSWORD_STRENGTH_H

#include <memory>
#include <string>

#include "widgets/widget.h"

namespace XER::UI::Widgets {

// Password strength meter — a four-segment bar under the password
// field scoring the candidate as it's typed. The estimator is a
// zxcvbn-inspired heuristic: length and character variety build the
// score, while sequences (abcd), repeats (aaa), keyboard walks
// (qwerty), dates and l33t-only substitutions drag it down — the
// patterns real crackers exploit, per the zxcvbn paper's rationale.
// Feedback names the weakest problem, not just a bare color.
class PasswordStrength final : public Widget {
public:
    static std::shared_ptr<PasswordStrength> Create();

    void SetPassword(const std::string& password);

    void Render(Rendering::Renderer& renderer, const Theme::Tokens& tokens) override;
    void Layout(const Layout::Rect& bounds) override;
    using Widget::Layout;
    bool HandleEvent(const Event& event) override;

    Layout::Size GetMinSize() const override;
    Layout::Size GetPreferredSize() const override;
    Layout::Size GetMaxSize() const override;

private:
    PasswordStrength();

    // Returns 0..4 and writes a short feedback string.
    static int Score(const std::string& password, std::string* feedback);

    std::string password_;
};

} // namespace XER::UI::Widgets

#endif // XER_UI_WIDGETS_PASSWORD_STRENGTH_H
