#pragma once
#include "mix.h"
#include "scene_view.h"
namespace XER::Surround {
struct Panels {
    Rect matrix, meters, readout, room, controls, drop, footer;
    static Panels Place(Rect b);
};

class Monitor final : public W::Widget {
    Scene& scene_;
    Panels panels_;

   public:
    explicit Monitor(Scene& scene) : scene_(scene) {}
    int selected = -1;
    bool demo = false, linked = false;
    Levels signal;
    std::function<void(int, int)> route;
    std::function<void(std::string)> drop;
    Size GetMinSize() const override {
        return {0, 0};
    }
    Size GetPreferredSize() const override {
        return {1280, 810};
    }
    Size GetMaxSize() const override {
        return {10000, 10000};
    }
    void Layout(const Rect& b) override {
        SetBounds(b);
        panels_ = Panels::Place(b);
    }
    void Render(UI::Rendering::Renderer&, const UI::Theme::Tokens&) override;
    bool HandleEvent(const W::Event&) override;
};
}  // namespace XER::Surround
