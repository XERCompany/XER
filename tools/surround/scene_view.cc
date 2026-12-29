#include "scene_view.h"
#include "ui/rendering/renderer.h"
#include <numbers>
#include <format>

namespace XER::Surround {
using UI::Rendering::Renderer;
using UI::Theme::Color;
using Button = W::MouseButton;
namespace {
constexpr Color mint{.43f, 1.f, .16f}, gold{1, .72f, .25f}, pale{.77f, .85f, .94f};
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
    return std::max(1.f, std::min(GetBounds().width, GetBounds().height * 1.39f)) / span_;
}

double SceneView::Perspective() const {
    return std::abs(std::sin(2 * pitch_)) / std::max(27., span_ * 1.6);
}

Point SceneView::ProjectPoint(SpatialPoint p) const {
    const auto b = GetBounds();
    const double horizontal = p.x * std::cos(yaw_) + p.y * std::sin(yaw_);
    const double depth = p.y * std::cos(yaw_) - p.x * std::sin(yaw_);
    const double vertical = depth * std::sin(pitch_) + p.z * std::cos(pitch_);
    const double depthAxis = depth * std::cos(pitch_) - p.z * std::sin(pitch_);
    const double perspective = 1.0 / std::max(.42, 1 + depthAxis * Perspective());
    return {float(b.x + b.width / 2 + pan_.x + horizontal * Scale() * perspective),
            float(b.y + b.height / 2 + pan_.y - vertical * Scale() * perspective)};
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

void SceneView::RevealOrbit() {
    // A horizontal orbit collapses to a line in front or side elevation.
    if (std::abs(std::sin(pitch_)) < .16) View(28, 35);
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
    // Fill projected faces in scan lines. This works with every XER renderer.
    auto face = [&](std::array<SpatialPoint, 4> corners, Color c) {
        Point v[4];
        for (int i = 0; i < 4; ++i) v[i] = ProjectPoint(corners[i]);
        for (float y = bounds.y; y < bounds.Bottom(); ++y) {
            float lo = bounds.Right(), hi = bounds.x;
            for (int i = 0; i < 4; ++i) {
                auto a = v[i], b = v[(i + 1) % 4];
                if ((a.y <= y) == (b.y <= y)) continue;
                float x = a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y);
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
            if (hi > lo) r.FillRect({lo, y, hi - lo, 1.1f}, c, 0);
        }
    };
    constexpr double floor = -1.5, roof = 3.5;
    double back = std::cos(yaw_) >= 0 ? 4 : -4;
    double side = std::sin(yaw_) >= 0 ? -5 : 5;
    const Color silver{.64f, .69f, .73f};
    auto walls = [&] {
        if (std::abs(std::cos(pitch_)) < .05) return;
        face({{{-5, back, floor}, {5, back, floor}, {5, back, roof}, {-5, back, roof}}},
             {.35f, .39f, .43f});
        face({{{side, -4, floor}, {side, 4, floor}, {side, 4, roof}, {side, -4, roof}}},
             {.44f, .48f, .51f});
        for (int i = -5; i <= 5; ++i)
            line({double(i), back, floor}, {double(i), back, roof}, silver);
        for (int i = -4; i <= 4; ++i)
            line({side, double(i), floor}, {side, double(i), roof}, silver);
        for (double z = floor; z <= roof; z += 1) {
            line({-5, back, z}, {5, back, z}, silver);
            line({side, -4, z}, {side, 4, z}, silver);
        }
    };
    if (pitch_ >= 0) walls();
    face({{{-5, -4, floor}, {5, -4, floor}, {5, 4, floor}, {-5, 4, floor}}},
         {.25f, .29f, .33f});
    for (double x = -5; x <= 5; ++x) line({x, -4, floor}, {x, 4, floor}, {.45f, .51f, .56f});
    for (double y = -4; y <= 4; ++y) line({-5, y, floor}, {5, y, floor}, {.45f, .51f, .56f});
    if (pitch_ < 0) walls();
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
        line({p.x, p.y, floor}, p, color);
        Sphere(r, ProjectPoint({p.x, p.y, floor}), 3, color);
        if (active) {
            const auto& keys = clip.placement.keys;
            for (size_t k = 0; k < keys.size(); ++k) {
                if (k) line(keys[k - 1].position, keys[k].position, gold, 2);
                if (!clip.orbit.active || k == 0 || k + 1 == keys.size())
                    Sphere(r, ProjectPoint(keys[k].position), 4, gold);
            }
            if (clip.orbit.active && !keys.empty()) {
                const auto& o = clip.orbit;
                const SpatialPoint pivot{o.x, o.y, o.z + o.height};
                const Color accent{.20f, .96f, .87f};
                line(pivot, p, accent, 1);
                Sphere(r, ProjectPoint(pivot), 5, accent);
                const double a = std::atan2(p.x - o.x, p.y - o.y);
                const double sign = o.clockwise ? 1 : -1;
                const double step = std::min(.4, o.radius * .25);
                for (double side : {-.55, .55}) {
                    SpatialPoint tip{p.x + sign * step * std::cos(a),
                                     p.y - sign * step * std::sin(a), p.z};
                    SpatialPoint base{p.x + step * side * std::sin(a),
                                      p.y + step * side * std::cos(a), p.z};
                    line(base, tip, gold, 2);
                }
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
        label({center.x + (active ? 6.f : 0.f), center.y}, std::format("{:02}", i + 1), color);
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
                const auto b = GetBounds();
                const double v = (b.y + b.height / 2 + pan_.y - mouse.y) / Scale();
                const double denom = std::sin(pitch_) - v * Perspective() * std::cos(pitch_);
                if (std::abs(denom) > .05) {
                    double depth = (v * (1 - target_.z * std::sin(pitch_) * Perspective()) -
                                    target_.z * std::cos(pitch_)) /
                                   denom;
                    double h = (mouse.x - b.x - b.width / 2 - pan_.x) / Scale() *
                               (1 + Perspective() * (depth * std::cos(pitch_) -
                                                     target_.z * std::sin(pitch_)));
                    target_.x = std::cos(yaw_) * h - std::sin(yaw_) * depth;
                    target_.y = std::sin(yaw_) * h + std::cos(yaw_) * depth;
                } else {
                    target_.x += std::cos(yaw_) * dx / Scale();
                    target_.y += std::sin(yaw_) * dx / Scale();
                    target_.z -= dy / Scale();
                }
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
