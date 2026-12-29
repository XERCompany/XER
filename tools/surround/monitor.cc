#include "monitor.h"
#include "ui/rendering/renderer.h"
#include <format>

namespace XER::Surround {
namespace {
using UI::Theme::Color;
constexpr Color panel{.105f, .12f, .14f}, line{.22f, .25f, .28f}, muted{.61f, .67f, .71f},
    white{.89f, .93f, .96f}, green{.44f, .96f, .32f}, teal{.21f, .88f, .79f},
    gold{1, .82f, .23f}, orange{1, .51f, .18f}, dark{.052f, .063f, .075f};

float Db(float v) {
    return std::max(-60.f, 20 * std::log10(std::max(.000001f, v)));
}
Rect Cells(Rect b) {
    return {b.x + 40, b.y + 64, b.width - 52, b.height - 103};
}
}  // namespace

Panels Panels::Place(Rect b) {
    const float split = std::clamp(b.width * .274f, 278.f, 440.f);
    const float right = std::clamp(b.width * .219f, 268.f, 335.f);
    const float y = b.y + 60, h = b.height - 188;
    const float top = std::clamp(h * .30f, 134.f, 250.f);
    Rect matrix{b.x + 12, y, split, h - 125};
    Rect drop{matrix.x, matrix.Bottom() + 8, split, 117};
    Rect meters{matrix.Right() + 8, y, b.width - split - right - 40, top};
    Rect numbers{meters.Right() + 8, y, right, top};
    Rect room{meters.x, meters.Bottom() + 8, meters.width, h - top - 8};
    Rect control{numbers.x, room.y, numbers.width, room.height};
    return {matrix,
            meters,
            numbers,
            room,
            control,
            drop,
            {b.x + 12, b.Bottom() - 120, b.width - 24, 110}};
}

void Monitor::Render(UI::Rendering::Renderer& r, const UI::Theme::Tokens&) {
    const auto& p = panels_;
    r.FillRect(GetBounds(), dark, 0);
    auto text = [&](float x, float y, float w, const std::string& value, Color color,
                    float size = 12) {
        UI::Rendering::TextStyle s{};
        s.color = color;
        s.size = size;
        s.nowrap = s.ellipsis = true;
        s.weight = 500;
        r.DrawText(value, {x, y, w, 20}, s);
    };
    for (auto b : {p.matrix, p.meters, p.readout, p.controls, p.drop, p.footer, p.room}) {
        r.FillRect(b, panel, 5);
        r.StrokeRect(b, line, 1, 5);
    }
    auto title = [&](Rect b, const char* label, const std::string& value) {
        text(b.x + 12, b.y + 7, b.width - 92, label, white, 13);
        text(b.Right() - 73, b.y + 7, 68, value, teal, 11);
        r.DrawLine({b.x + 1, b.y + 33}, {b.Right() - 1, b.y + 33}, line, 1);
    };
    auto b = p.matrix;
    title(b, "МАТРИЦА КАНАЛОВ", "16 × 16");
    auto cells = Cells(b);
    float dx = cells.width / 16, dy = cells.height / 16;
    int count = std::min(int(scene_.sources.size()), 16);
    for (int i = 0; i < 16; ++i) {
        auto number = std::format("{:02}", i + 1);
        float y = cells.y + dy * (i + .5f);
        float x = cells.x + dx * (i + .5f);
        if (i == selected) {
            r.FillRect({cells.x + dx * i, cells.y, dx, cells.height}, {.16f, .21f, .19f}, 1);
        }
        text(x - 6, cells.y - 24, 18, number, i == selected ? gold : muted, dx < 17 ? 9 : 10);
        text(b.x + 10, y - 10, 26, number, i < count ? white : muted, 11);
    }
    for (int i = 0; i < 16; ++i) {
        float y = cells.y + dy * (i + .5f);
        if (i < count && signal.peaks[i] > .001f) r.FillRect({b.x + 28, y - 4, 3, 8}, green, 1);
        for (int j = 0; j < 16; ++j) {
            float x = cells.x + dx * (j + .5f);
            bool on = i < count && j < count &&
                      (linked ? i == j : scene_.sources[i].routes & (1u << j));
            Color c = on ? (j == selected             ? gold
                            : signal.peaks[i] > .001f ? green
                                                      : teal)
                         : (i < count && j < count ? Color{.31f, .35f, .38f}
                                                   : Color{.18f, .21f, .24f});
            float rad = std::min({dx * .28f, dy * .28f, 5.6f});
            r.FillRect({x - rad, y - rad, rad * 2, rad * 2}, c, rad);
            if (on) r.FillRect({x - 1.4f, y - 1.4f, 2.8f, 2.8f}, white, 1.4f);
        }
    }
    text(
        b.x + 12, b.Bottom() - 30, b.width - 20,
        linked ? "VideoEditor   /   выбор источника" : "Строки — входы    /    Столбцы — точки",
        muted, 11);
    b = p.drop;
    r.StrokeRectDashed({b.x + 10, b.y + 9, b.width - 20, 49}, teal, 1, 4, 1);
    text(b.x + 22, b.y + 13, b.width - 35, "Перетащите аудио сюда", teal, 13);
    text(b.x + 22, b.y + 32, b.width - 35, "WAV    FLAC    MP3    AAC    OGG    M4A", muted,
         10);

    b = p.meters;
    title(b, "УРОВНИ ВХОДОВ", demo ? "DEMO" : "dBFS");
    Rect ladder{b.x + 36, b.y + 43, b.width - 47, b.height - 71};
    float step = ladder.width / 16;
    for (int db : {0, -12, -24, -36, -48, -60}) {
        auto y = ladder.y - ladder.height * db / 60;
        text(b.x + 7, y - 10, 28, std::to_string(db), muted, 10);
        r.DrawLine({ladder.x, y}, {ladder.Right(), y}, line, 1);
    }
    for (int i = 0; i < 16; ++i) {
        float x = ladder.x + step * (i + .5f);
        float width = std::min(11.f, step * .53f);
        float level = Db(signal.peaks[i]);
        for (int j = 0; j < 30; ++j) {
            float h = ladder.height / 30;
            float y = ladder.Bottom() - h * (j + 1);
            Color c = j >= 28 ? orange : j >= 24 ? gold : green;
            r.FillRect({x - width / 2, y, width, std::max(1.f, h - 1)},
                       level > -60 + j * 2 ? c : dark, 0);
        }
        text(x - 7, b.Bottom() - 24, 18, std::format("{:02}", i + 1),
             i == selected ? gold : muted, 10);
    }
    b = p.readout;
    title(b, "СТЕРЕОВЫХОД", "48 kHz");
    float h = (b.height - 42) / 4;
    int row = 0;
    auto stat = [&](const char* label, std::string value, Color c) {
        float y = b.y + 37 + (row++ + .5f) * h - 10;
        text(b.x + 12, y, 123, label, muted);
        text(b.x + b.width * .51f, y, b.width * .49f - 8, value, c, 14);
    };
    auto db = [](float v) {
        return v < .001f ? std::string("−∞  dBFS") : std::format("{:.1f}  dBFS", Db(v));
    };
    stat("Пик   L", db(signal.left), green);
    stat("Пик   R", db(signal.right), green);
    stat("RMS", db(signal.rms), teal);
    stat("Источники", std::format("{:02}   /   16", scene_.sources.size()), gold);
}

bool Monitor::HandleEvent(const W::Event& e) {
    if (e.type == W::Event::Type::FileDrop) {
        drop(e.text);
        return true;
    }
    if (e.type != W::Event::Type::Click) return false;
    auto b = Cells(panels_.matrix);
    if (!b.Contains(e.position)) return false;
    int i = int((e.position.y - b.y) * 16 / b.height),
        j = int((e.position.x - b.x) * 16 / b.width);
    if (i < 16 && j < 16) route(i, j);
    return true;
}
}  // namespace XER::Surround
