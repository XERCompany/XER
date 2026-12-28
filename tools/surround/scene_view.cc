#include "scene_view.h"
#include "ui/rendering/renderer.h"
#include <numbers>

namespace XER::Surround {
using UI::Rendering::Renderer;
using UI::Theme::Color;
using Button = W::MouseButton;
namespace {
constexpr Color mint{.20f, .86f, .72f}, gold{1, .72f, .25f}, pale{.77f, .85f, .94f};
constexpr Color grid{.13f, .19f, .25f}, background{.052f, .086f, .125f};

void Sphere(Renderer& r, Point p, float radius, Color color) {
    for (int i = 0; i < 8; ++i) {
        const float t = i / 8.f;
        const float size = radius * (1 - t);
        const float shift = radius * t * .45f;
        const float gain = .47f + .83f * t;
        r.FillRect({p.x - size - shift, p.y - size - shift, 2 * size, 2 * size},
                   {std::min(1.f, color.r * gain), std::min(1.f, color.g * gain),
                    std::min(1.f, color.b * gain)},
                   size);
    }
    r.FillRect({p.x - radius * .5f, p.y - radius * .55f, 3, 3}, {1, 1, 1}, 1.5f);
}
}  // namespace

double SceneView::Scale() const {
    return std::max(1.f, GetBounds().width) / span_;
}

Point SceneView::ProjectPoint(SpatialPoint p) const {
    const auto b = GetBounds();
    const double horizontal = p.x * std::cos(yaw_) + p.y * std::sin(yaw_);
    const double depth = p.y * std::cos(yaw_) - p.x * std::sin(yaw_);
    const double vertical = depth * std::sin(pitch_) + p.z * std::cos(pitch_);
    return {float(b.x + b.width / 2 + pan_.x + horizontal * Scale()),
            float(b.y + b.height / 2 + pan_.y - vertical * Scale())};
}

void SceneView::View(double yaw, double pitch) {
    fromYaw_ = yaw_;
    fromPitch_ = pitch_;
    toYaw_ = yaw_ + std::remainder(yaw * std::numbers::pi / 180 - yaw_, 2 * std::numbers::pi);
    toPitch_ = pitch * std::numbers::pi / 180;
    camera_ = {};
    camera_.Set(1, .22f, UI::Motion::EaseInOutCubic);
    if (!camera_.Active()) {
        yaw_ = toYaw_;
        pitch_ = toPitch_;
    }
    pan_ = {};
    span_ = 16;
    Invalidate();
}

void SceneView::Tick(double dt) {
    if (!camera_.Active()) return;
    const double t = camera_.Update(float(dt));
    yaw_ = std::lerp(fromYaw_, toYaw_, t);
    pitch_ = std::lerp(fromPitch_, toPitch_, t);
    Invalidate();
}

void SceneView::Focus() {
    auto p = ProjectPoint(position);
    auto b = GetBounds();
    pan_.x += b.x + b.width / 2 - p.x;
    pan_.y += b.y + b.height / 2 - p.y;
    Invalidate();
}

void SceneView::Render(Renderer& r, const UI::Theme::Tokens&) {
    const auto bounds = GetBounds();
    r.FillRect(bounds, background, 8);
    r.PushClip(bounds);
    auto line = [&](SpatialPoint a, SpatialPoint b, Color c, float width = 1) {
        r.DrawLine(ProjectPoint(a), ProjectPoint(b), c, width);
    };
    auto label = [&](Point p, std::string text, Color c) {
        UI::Rendering::TextStyle style{};
        style.color = c;
        style.size = 13;
        style.nowrap = style.ellipsis = true;
        r.DrawText(text, {p.x + 15, p.y - 12, 170, 22}, style);
    };
    for (double i = -50; i <= 50; i += span_ > 35 ? 5 : 1) {
        line({i, -50, 0}, {i, 50, 0}, grid);
        line({-50, i, 0}, {50, i, 0}, grid);
    }
    const SpatialPoint origin{0, 0, 0};
    auto axis = [&](SpatialPoint p, Color c, const char* name) {
        line(origin, p, c, 2);
        label(ProjectPoint(p), name, c);
    };
    axis({2, 0, 0}, {1, .39f, .33f}, "X");
    axis({0, 2, 0}, mint, "Y");
    axis({0, 0, 2}, {.32f, .56f, 1}, "Z");
    Sphere(r, ProjectPoint(origin), 8, pale);
    label(ProjectPoint(origin), "Слушатель", pale);
    hits_.resize(scene_.sources.size());
    auto source = [&](int i) {
        const auto& clip = scene_.sources[i];
        const bool active = selected == i;
        const auto p = active ? position : PositionAt(clip.placement, clip.Time(scene_.cursor));
        auto center = hits_[i] = ProjectPoint(p);
        const Color color = active ? gold : clip.placement.enabled ? mint : pale;
        line({p.x, p.y, 0}, p, {.33f, .42f, .50f});
        if (active) {
            const auto& keys = clip.placement.keys;
            for (size_t k = 0; k < keys.size(); ++k) {
                if (k) line(keys[k - 1].position, keys[k].position, gold, 2);
                Sphere(r, ProjectPoint(keys[k].position), 4, gold);
            }
            Point previous{center.x + 16, center.y};
            for (int segment = 1; segment <= 40; ++segment) {
                const float angle = std::numbers::pi_v<float> * segment / 20;
                Point next{center.x + 16 * std::cos(angle), center.y + 16 * std::sin(angle)};
                r.DrawLine(previous, next, gold, 1);
                previous = next;
            }
        }
        Sphere(r, center, active ? 12 : 9, color);
        label({center.x + (active ? 6.f : 0.f), center.y}, clip.name, color);
    };
    for (int i = 0; i < int(hits_.size()); ++i)
        if (i != selected) source(i);
    if (selected >= 0 && selected < int(hits_.size())) source(selected);
    r.PopClip();
}

bool SceneView::HandleEvent(const W::Event& event) {
    using Type = W::Event::Type;
    const auto mouse = event.position;
    if (event.type == Type::MouseWheel) {
        span_ = std::clamp(span_ * std::pow(.88, event.wheel_delta / 120.), 2., 150.);
    } else if (event.type == Type::MouseDown) {
        camera_ = {};
        last_ = mouse;
        moved_ = false;
        if (event.mouse_button == Button::Left) {
            int hit = -1;
            double best = 18;
            for (int i = 0; i < int(hits_.size()); ++i) {
                double d = std::hypot(mouse.x - hits_[i].x, mouse.y - hits_[i].y);
                if (d < best || (d == best && i == selected)) {
                    hit = i;
                    best = d;
                }
            }
            if (hit < 0 || hit >= int(scene_.sources.size())) return false;
            select(hit);
            if (!editable) return true;
            target_ = position;
        }
        button_ = event.mouse_button;
    } else if (event.type == Type::MouseMove && button_ != Button::None) {
        float dx = mouse.x - last_.x, dy = mouse.y - last_.y;
        last_ = mouse;
        if (button_ == Button::Right) {
            yaw_ += dx * .007;
            pitch_ = std::clamp(pitch_ + dy * .006, -1.57, 1.57);
        } else if (button_ == Button::Middle) {
            pan_.x += dx;
            pan_.y += dy;
        } else if (editable) {
            if (event.is_shift)
                target_.z -= dy / Scale();
            else {
                double depth = 0;
                if (std::abs(std::sin(pitch_)) > .05)
                    depth = -dy / Scale() / std::sin(pitch_);
                else
                    target_.z -= dy / Scale();
                target_.x += std::cos(yaw_) * dx / Scale() - std::sin(yaw_) * depth;
                target_.y += std::sin(yaw_) * dx / Scale() + std::cos(yaw_) * depth;
            }
            auto bound = [&](double& v) {
                v = std::clamp(v, -50., 50.);
                return snap ? std::round(v * 4) / 4 : v;
            };
            SpatialPoint next{bound(target_.x), bound(target_.y), bound(target_.z)};
            if (next.x != position.x || next.y != position.y || next.z != position.z) {
                moved_ = true;
                change(next);
            }
        }
    } else if (event.type == Type::MouseUp) {
        bool apply = Moving() && editable && moved_;
        Cancel();
        if (apply) commit();
    } else
        return false;
    Invalidate();
    return true;
}
}  // namespace XER::Surround
