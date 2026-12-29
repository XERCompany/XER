#pragma once
#include "studio_client.h"
#include "ui/widgets/widget.h"
#include <functional>
#include "ui/motion/motion.h"

namespace XER::Surround {
namespace W = UI::Widgets;
using UI::Layout::Point;
using UI::Layout::Rect;
using UI::Layout::Size;

class SceneView final : public W::Widget {
   public:
    explicit SceneView(Scene& scene) : scene_(scene) {}
    Size GetMinSize() const override {
        return {220, 240};
    }
    Size GetPreferredSize() const override {
        return {700, 560};
    }
    Size GetMaxSize() const override {
        return {10000, 10000};
    }
    void Layout(const Rect& bounds) override {
        SetBounds(bounds);
    }
    void Render(UI::Rendering::Renderer&, const UI::Theme::Tokens&) override;
    bool HandleEvent(const W::Event&) override;
    void View(double yaw, double pitch);
    void Focus();
    void RevealOrbit();
    void Tick(double dt) override;
    void Cancel() {
        button_ = W::MouseButton::None;
    }
    bool Moving() const {
        return button_ == W::MouseButton::Left;
    }
    int selected = -1;
    bool editable = false, snap = false;
    SpatialPoint position;
    std::function<void(int)> select;
    std::function<void(SpatialPoint)> change;
    std::function<void()> commit;

   private:
    Point ProjectPoint(SpatialPoint p) const;
    double Scale() const;
    double Perspective() const;
    Scene& scene_;
    double yaw_ = .49, pitch_ = .56, span_ = 16;
    UI::Motion::Tween camera_;
    double fromYaw_ = 0, fromPitch_ = 0, toYaw_ = 0, toPitch_ = 0;
    Point pan_{}, last_{};
    SpatialPoint target_;
    W::MouseButton button_ = W::MouseButton::None;
    std::vector<Point> hits_;
    bool moved_ = false;
};
}  // namespace XER::Surround
