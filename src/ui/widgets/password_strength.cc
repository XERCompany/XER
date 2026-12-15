#include "widgets/password_strength.h"
#include "style/style_values.h"

#include <algorithm>
#include <cctype>

#include "rendering/renderer.h"

namespace XER::UI::Widgets {

namespace {
constexpr float kBarHeight = 5.0f;
constexpr float kSegmentGap = 3.0f;
constexpr float kFeedbackHeight = 14.0f;
constexpr float kFeedbackGap = 4.0f;

bool IsSequence(const std::string& s) {
    // Detects runs like "abcd" or "4321" of length >= 3.
    int run = 1;
    for (std::size_t i = 1; i < s.size(); ++i) {
        const int diff = s[i] - s[i - 1];
        if (diff == 1 || diff == -1) {
            if (++run >= 3) return true;
        } else {
            run = 1;
        }
    }
    return false;
}

bool HasRepeat(const std::string& s) {
    int run = 1;
    for (std::size_t i = 1; i < s.size(); ++i) {
        if (s[i] == s[i - 1]) {
            if (++run >= 3) return true;
        } else {
            run = 1;
        }
    }
    return false;
}

bool IsKeyboardWalk(const std::string& password) {
    static const char* rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm",
                                 "1234567890"};
    std::string lower = password;
    for (auto& c : lower) c = static_cast<char>(std::tolower(c));
    for (const char* row : rows) {
        const std::string r = row;
        for (std::size_t i = 0; i + 3 <= r.size(); ++i) {
            if (lower.find(r.substr(i, 3)) != std::string::npos) {
                return true;
            }
        }
    }
    return false;
}
} // namespace

PasswordStrength::PasswordStrength() = default;

std::shared_ptr<PasswordStrength> PasswordStrength::Create() {
    return std::shared_ptr<PasswordStrength>(new PasswordStrength());
}

void PasswordStrength::SetPassword(const std::string& password) {
    password_ = password;
    Invalidate();
}

int PasswordStrength::Score(const std::string& password,
                            std::string* feedback) {
    if (password.empty()) {
        *feedback = "";
        return 0;
    }
    int score = 0;
    const std::size_t len = password.size();
    bool lower = false, upper = false, digit = false, symbol = false;
    for (unsigned char c : password) {
        if (std::islower(c)) lower = true;
        else if (std::isupper(c)) upper = true;
        else if (std::isdigit(c)) digit = true;
        else symbol = true;
    }
    const int variety = lower + upper + digit + symbol;

    // Length carries the score — crackers brute-force short passwords
    // regardless of variety.
    if (len >= 8) ++score;
    if (len >= 12) ++score;
    if (len >= 16) ++score;
    // Variety tops it up.
    if (variety >= 3) ++score;
    if (variety == 4 && len >= 10) ++score;
    score = std::min(4, score);

    // Pattern penalties — the zxcvbn insight that composition rules
    // miss: "Password1!" passes every rule and falls instantly.
    std::string problem;
    if (IsKeyboardWalk(password)) {
        score = std::min(score, 1);
        problem = "avoid keyboard patterns";
    } else if (IsSequence(password)) {
        score = std::min(score, 2);
        problem = "avoid sequences like abc";
    } else if (HasRepeat(password)) {
        score = std::min(score, 2);
        problem = "avoid repeated characters";
    } else if (len < 8) {
        problem = "use at least 8 characters";
    } else if (variety < 3) {
        problem = "mix letters, numbers and symbols";
    } else if (score >= 4) {
        problem = "excellent";
    } else if (score == 3) {
        problem = "strong";
    } else {
        problem = "add length for a stronger password";
    }
    *feedback = problem;
    return score;
}

void PasswordStrength::Layout(const Layout::Rect& bounds) {
    SetBounds(bounds);
}

bool PasswordStrength::HandleEvent(const Event&) {
    return false;
}

void PasswordStrength::Render(Rendering::Renderer& renderer,
                              const Theme::Tokens& tokens) {
    const auto b = GetBounds();
    if (b.width <= 0.0f) return;

    std::string feedback;
    const int score = Score(password_, &feedback);
    if (password_.empty()) return;

    // Four segments; filled count = score (min 1 while anything is
    // typed). Color walks red → amber → green with the score.
    static const Theme::Color kColors[] = {
        {0.85f, 0.25f, 0.2f, 1.0f},   // weak
        {0.9f, 0.55f, 0.15f, 1.0f},   // fair
        {0.9f, 0.8f, 0.2f, 1.0f},     // good
        {0.55f, 0.75f, 0.25f, 1.0f},  // strong
        {0.25f, 0.7f, 0.35f, 1.0f},   // excellent
    };
    const int filled = std::max(1, score);
    const float seg_w =
        (b.width - 3.0f * kSegmentGap) / 4.0f;
    const int color_idx = password_.empty() ? 0 : std::min(4, score);
    for (int i = 0; i < 4; ++i) {
        const Layout::Rect seg{b.x + static_cast<float>(i) *
                                          (seg_w + kSegmentGap),
                               b.y, seg_w, kBarHeight};
        const bool on = i < filled;
        renderer.FillRect(seg,
                          on ? kColors[color_idx] : tokens.secondary,
                          kBarHeight * 0.5f);
    }

    Rendering::TextStyle fb_style;
    fb_style.size = 11.0f;
    fb_style.color = tokens.muted;
    if (const auto xer_css_computed = GetComputedStyle())
        CSS::ApplyCssTextOverrides(*xer_css_computed, &fb_style);
    renderer.DrawText(feedback,
                      {b.x, b.y + kBarHeight + kFeedbackGap, b.width,
                       kFeedbackHeight},
                      fb_style);
}

Layout::Size PasswordStrength::GetMinSize() const { return {100.0f, 24.0f}; }

Layout::Size PasswordStrength::GetPreferredSize() const {
    return {240.0f, kBarHeight + kFeedbackGap + kFeedbackHeight};
}

Layout::Size PasswordStrength::GetMaxSize() const {
    return {100000.0f, 30.0f};
}

} // namespace XER::UI::Widgets
