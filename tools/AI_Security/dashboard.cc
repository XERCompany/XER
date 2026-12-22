#include "dashboard.h"

#include "ui/layout/flex.h"
#include "ui/rendering/image_fit.h"
#include "ui/rendering/renderer.h"
#include "ui/theme/theme.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XER::Security {
using UI::Layout::Rect;
using UI::Layout::Size;
using UI::Rendering::Renderer;
using UI::Theme::Tokens;
namespace {

class Settings final : public W::Widget {
public:
    explicit Settings(Dashboard& dashboard) {
        const char* titles[]{"Camera source", "Object detector", "NSFW filter", "AI provider"};
        fields_ = {dashboard.source, dashboard.detector, dashboard.filter, dashboard.provider};
        actions_ = {dashboard.refresh, dashboard.clear_detector, dashboard.clear_filter};
        for (size_t i = 0; i < fields_.size(); ++i) {
            labels_[i] = std::make_shared<W::Label>(titles[i], true);
            labels_[i]->AddStyleClass("setting");
            AddChild(labels_[i]);
            AddChild(fields_[i]);
            if (i < actions_.size()) AddChild(actions_[i]);
        }
    }

    void Layout(const Rect& bounds) override {
        SetBounds(bounds);
        const float gap = std::clamp(bounds.height / 4, 64.f, 84.f);
        for (size_t i = 0; i < fields_.size(); ++i) {
            const float top = bounds.y + gap * i;
            labels_[i]->Layout({bounds.x, top, bounds.width, 22});
            Rect row{bounds.x, top + 24, bounds.width, 36};
            if (i == actions_.size()) {
                fields_[i]->Layout(row);
                continue;
            }
            const auto cells = UI::Layout::DistributeRow(row, {132, i ? 54.f : 76.f}, {1, 0}, 8);
            fields_[i]->Layout(cells[0]);
            actions_[i]->Layout(cells[1]);
        }
    }

    void Render(Renderer&, const Tokens&) override {}
    bool HandleEvent(const W::Event&) override { return false; }
    Size GetMinSize() const override { return {224, 256}; }
    Size GetPreferredSize() const override { return {264, 336}; }
    Size GetMaxSize() const override { return {100000, 100000}; }
private:
    std::array<std::shared_ptr<W::Label>, 4> labels_;
    std::array<std::shared_ptr<W::Widget>, 4> fields_;
    std::array<std::shared_ptr<W::Button>, 3> actions_;
};

}  // namespace

// Only the actual video and source-space detection overlays need custom
// painting. Text, state, controls, focus and input belong to XER widgets.
class Dashboard::Video final : public W::Widget {
public:
    Video() {
        message_ = std::make_shared<W::Label>();
        message_->SetStyleId("preview-message");
        AddChild(message_);
    }

    void SetFrame(std::shared_ptr<const MVE::CctvFrame> frame, bool active) {
        if (frame_ == frame && active_ == active && initialized_) return;
        initialized_ = true;
        active_ = active;
        frame_ = std::move(frame);
        bgra_.clear();
        if (frame_ && frame_->image.Valid()) {
            bgra_ = frame_->image.pixels;
            for (size_t i = 0; i + 3 < bgra_.size(); i += 4) std::swap(bgra_[i], bgra_[i + 2]);
        }
        message_->SetVisible(bgra_.empty());
        if (bgra_.empty()) {
            message_->SetText(!active ? "Camera offline" : frame_ && !frame_->error.empty() ?
                "Analysis unavailable" : frame_ && frame_->moderation && !frame_->moderation->allowed ?
                "Frame hidden by NSFW filter" : "Waiting for video");
        }
        Invalidate();
    }

    void Render(Renderer& r, const Tokens& t) override {
        const Rect bounds = GetBounds();
        r.FillRect(bounds, {0.035f, 0.065f, 0.075f}, t.radius_large);
        if (bgra_.empty()) {
            r.FreeResource(1);
            return;
        }
        const float iw = float(frame_->image.width), ih = float(frame_->image.height);
        const auto dst = UI::Rendering::FitImage({iw, ih}, bounds, 2).destination;
        if (!r.DrawVideoPixels(bgra_.data(), 1, frame_->image.width, frame_->image.height,
                               dst, 1, t.radius_medium)) return;
        r.PushClip(dst);
        const UI::Theme::Color mint{0.25f, 1, 0.76f};
        UI::Rendering::TextStyle style{};
        style.color = {0.03f, 0.05f, 0.07f};
        style.weight = 600;
        style.size = 13;
        style.ellipsis = style.nowrap = true;
        for (const auto& obj : frame_->objects) {
            const Rect box{dst.x + obj.x0 * dst.width / iw, dst.y + obj.y0 * dst.height / ih,
                           (obj.x1 - obj.x0) * dst.width / iw, (obj.y1 - obj.y0) * dst.height / ih};
            r.StrokeRect(box, mint, 2, 3);
            Rect tag{std::clamp(box.x, dst.x, std::max(dst.x, dst.Right() - 144)),
                     std::max(dst.y, box.y - 23), 144, 23};
            r.FillRect(tag, mint, 3);
            r.DrawText(obj.label + " #" + std::to_string(obj.track_id) + "  " +
                       std::to_string(int(100 * obj.confidence)) + "%",
                       {tag.x + 6, tag.y + 2, 134, 20}, style);
        }
        r.PopClip();
    }

    void Layout(const Rect& b) override {
        SetBounds(b);
        message_->Layout({b.x, b.y + b.height / 2 - 18, b.width, 36});
    }
    bool HandleEvent(const W::Event&) override { return false; }
    Size GetMinSize() const override { return {240, 150}; }
    Size GetPreferredSize() const override { return {800, 450}; }
    Size GetMaxSize() const override { return {100000, 100000}; }
private:
    std::shared_ptr<const MVE::CctvFrame> frame_;
    std::vector<uint8_t> bgra_;
    std::shared_ptr<W::Label> message_;
    bool active_ = false, initialized_ = false;
};

std::shared_ptr<W::Widget> Dashboard::Preview() const { return video_; }

std::string_view Dashboard::Styles() {
    return R"CSS(
        #monitor-title { font-size: 22px; font-weight: 650; }
        #preview-message { color: #ecf4f7; font-size: 19px; font-weight: 600; text-align: center; }
        .setting { font-size: 13px; font-weight: 500; }
        #stream-state { font-weight: 600; text-overflow: ellipsis; white-space: nowrap; }
        #stream-state[error=true] { color: #e4554d; }
        #start-monitor { border-radius: 8px; font-weight: 600; }
    )CSS";
}

Dashboard::Dashboard() {
    title_ = std::make_shared<W::Label>("AI Security");
    title_->SetStyleId("monitor-title");
    subtitle_ = std::make_shared<W::Label>("XER  /  MVE", true);
    theme = std::make_shared<W::Button>("Light mode", W::ButtonStyle::Outline);
    badge_ = std::make_shared<W::Badge>("Offline", W::BadgeVariant::Secondary);
    divider_ = std::make_shared<W::Separator>();
    video_ = std::make_shared<Video>();
    status_ = std::make_shared<W::Label>();
    status_->SetStyleId("stream-state");
    privacy_ = std::make_shared<W::Label>("Local preview only. No recording or uploads.", true);
    active_provider_ = std::make_shared<W::Label>("", true);
    AddChild(title_);
    AddChild(subtitle_);
    AddChild(badge_);
    AddChild(theme);
    AddChild(divider_);
    AddChild(video_);
    const char* titles[]{"Analyzed", "Skipped", "Hidden", "Analysis time"};
    for (size_t i = 0; i < counters_.size(); ++i) {
        counters_[i] = W::StatCard::Create();
        counters_[i]->SetLabel(titles[i]);
        AddChild(counters_[i]);
    }
    AddChild(status_);
    AddChild(privacy_);
    AddChild(active_provider_);
    source = std::make_shared<W::Select>();
    refresh = std::make_shared<W::Button>("Refresh", W::ButtonStyle::Outline);
    detector = std::make_shared<W::Button>("Choose model", W::ButtonStyle::Outline);
    filter = std::make_shared<W::Button>("Choose model", W::ButtonStyle::Outline);
    clear_detector = std::make_shared<W::Button>("Off", W::ButtonStyle::Ghost);
    clear_filter = std::make_shared<W::Button>("Off", W::ButtonStyle::Ghost);
    clear_detector->SetTooltip("Disable object detection");
    clear_filter->SetTooltip("Disable NSFW filtering");
    provider = std::make_shared<W::Select>(std::vector<std::string>{
        "Automatic", "DirectML only", "CUDA only", "CPU"}, 0);
    start = std::make_shared<W::Button>("Start monitoring", W::ButtonStyle::Primary);
    start->SetStyleId("start-monitor");
    start->SetSize(W::ButtonSize::Large);
    settings_ = std::make_shared<W::Card>();
    settings_->SetTitle("Monitoring");
    settings_->SetDensity(W::Card::Density::Compact);
    settings_->SetContent(std::make_shared<Settings>(*this));
    settings_->SetFooter(start);
    AddChild(settings_);
    Update({}, false, false, {}, {});
}

void Dashboard::Update(const MVE::CctvSnapshot& snapshot, bool running, bool stopping,
                       const std::string& error, const std::string& selected) {
    const auto f = snapshot.latest;
    video_->SetFrame(f, running);
    if (running_ != running || stopping) {
        settings_->GetContent()->SetEnabled(!running);
        for (const auto& control : settings_->GetContent()->GetChildren()) control->SetEnabled(!running);
        start->SetEnabled(!stopping);
        start->SetText(stopping ? "Stopping..." : running ? "Stop monitoring" : "Start monitoring");
        start->SetStyle(running ? W::ButtonStyle::Destructive : W::ButtonStyle::Primary);
        running_ = running;
    }
    const bool live = f && f->image.Valid() && running && !stopping;
    const std::string issue = !error.empty() ? error : f ? f->error : std::string{};
    badge_->SetText(!issue.empty() ? "Error" : live ? "Live" : running ? "Pending" : "Offline");
    badge_->SetVariant(!issue.empty() ? W::BadgeVariant::Destructive :
                       live ? W::BadgeVariant::Accent : W::BadgeVariant::Secondary);
    status_->SetText(!issue.empty() ? issue : stopping ? "Stopping" : !running ? "Ready" :
                     f && f->motion ? "Motion detected" : "Monitoring");
    status_->SetTooltip(issue);
    status_->SetStyleAttribute("error", issue.empty() ? "false" : "true");
    active_provider_->SetText(selected.empty() ? "" : "Active: " + selected);
    counters_[0]->SetValue(std::to_string(snapshot.processed));
    counters_[1]->SetValue(std::to_string(snapshot.dropped));
    counters_[2]->SetValue(std::to_string(snapshot.blocked));
    counters_[3]->SetValue(f ? std::to_string(std::lround(f->processing_ms)) + " ms" : "--");
}

std::shared_ptr<UI::Core::UiEventBus> Dashboard::Events() {
    auto events = std::make_shared<UI::Core::UiEventBus>();
    events->AddEventFilter([target = weak_from_this()](W::Event& event) {
        if (event.type != W::Event::Type::KeyDown || event.key != W::KeyCode::Escape) return true;
        auto dashboard = target.lock();
        return !dashboard || !dashboard->HandleEvent(event);
    });
    return events;
}

bool Dashboard::HandleEvent(const W::Event& event) {
    if (running_ && start->IsEnabled() && event.type == W::Event::Type::KeyDown &&
        event.key == W::KeyCode::Escape) {
        W::Event click;
        click.type = W::Event::Type::Click;
        click.mouse_button = W::MouseButton::Left;
        start->HandleEvent(click);
        return true;
    }
    return false;
}

void Dashboard::Layout(const Rect& b) { Layout(b, UI::Theme::Provider{}.GetTokens()); }

void Dashboard::Layout(const Rect& b, const Tokens& tokens) {
    SetBounds(b);
    const float x = b.x + 20, y = b.y + 16;
    const float left = b.width - 356;
    title_->Layout({x, y, 146, 36});
    subtitle_->Layout({x + 150, y + 6, 114, 26});
    badge_->Layout({x + 268, y + 6, 85, 25});
    theme->Layout({b.Right() - 138, y, 118, 36});
    divider_->Layout({b.x, y + 50, b.width, 1});
    settings_->Layout({b.Right() - 316, y + 68, 296, b.height - 104}, tokens);
    video_->Layout({x, y + 68, left, b.height - 272});
    const auto cells = UI::Layout::DistributeRow(
        {x, b.Bottom() - 176, left, 96}, {140, 140, 140, 140}, {1, 1, 1, 1}, 8);
    for (size_t i = 0; i < cells.size(); ++i) counters_[i]->Layout(cells[i]);
    status_->Layout({x, b.Bottom() - 69, left - 220, 23});
    active_provider_->Layout({x + left - 206, b.Bottom() - 69, 206, 23});
    privacy_->Layout({x, b.Bottom() - 42, left, 23});
}

}  // namespace XER::Security
