#include <windows.h>
#include <objbase.h>
#include "scene_view.h"
#include "ui/core/application.h"
#include "ui/core/window.h"
#include "ui/rendering/windows/software_renderer.h"
#include "ui/widgets/button.h"
#include "ui/widgets/label.h"
#include "ui/widgets/scrub_number_field.h"
#include "ui/widgets/select.h"
#include "ui/widgets/widget_tree.h"
#include <format>
#include <numbers>
#include "ui/layout/flex.h"
#include <fstream>
#include <chrono>

namespace XER::Surround {
namespace {
using Clock = std::chrono::steady_clock;
using Button = std::shared_ptr<W::Button>;
using Label = std::shared_ptr<W::Label>;
using Field = std::shared_ptr<W::ScrubNumberField>;

Scene Example() {
    Scene scene;
    scene.cursor = 2;
    scene.status = "Демонстрация   /   локальная сцена без звука";
    for (auto [name, point] : std::initializer_list<std::pair<std::string, SpatialPoint>>{
             {"A1   Голос", {-2, 3, 1}},
             {"A2   Атмосфера", {3, 4, 2}},
             {"A3   Движение", {4, -2, 1}},
             {"A4   Фон", {-4, -2, 0}}}) {
        Source clip;
        clip.name = clip.id = name;
        clip.placement.enabled = true;
        clip.placement.position = point;
        scene.sources.push_back(clip);
    }
    scene.sources.front().placement.keys = {{0, {-4, 1, 0}}, {2, {-2, 3, 1}}, {6, {1, 5, 2}}};
    return scene;
}

class Studio final : public W::Widget {
    Scene scene_;
    std::unique_ptr<Client> client_;
    std::shared_ptr<SceneView> view_ = std::make_shared<SceneView>(scene_);
    std::shared_ptr<W::Select> clips_ = std::make_shared<W::Select>();
    std::shared_ptr<W::Select> keys_ = std::make_shared<W::Select>();
    Field axes_[3];
    Label title_, status_, clock_, heading_, coords_, motion_, hint_, axisNames_[3];
    std::vector<Button> cameras_, presets_;
    Button stereo_, record_, add_, remove_, snap_;
    std::string waiting_;
    Clock::time_point deadline_;
    bool syncing_ = false;
    bool Editing() const {
        for (const auto& axis : axes_)
            if (axis->IsEditing() || axis->IsScrubbing()) return true;
        return false;
    }
    unsigned sequence_ = 0;

    Label Text(std::string text, bool muted = false) {
        auto label = std::make_shared<W::Label>(text, muted);
        AddChild(label);
        return label;
    }

    Button Action(std::string text, std::function<void()> fn,
                  W::ButtonStyle style = W::ButtonStyle::Secondary) {
        auto button = std::make_shared<W::Button>(text, style);
        button->SetOnClick(std::move(fn));
        AddChild(button);
        return button;
    }

    Source* Selected() {
        int i = view_->selected;
        return i >= 0 && i < int(scene_.sources.size()) ? &scene_.sources[i] : nullptr;
    }

    void Position(SpatialPoint p, bool sync = true) {
        view_->position = p;
        if (sync) {
            syncing_ = true;
            axes_[0]->SetValue(float(p.x));
            axes_[1]->SetValue(float(p.y));
            axes_[2]->SetValue(float(p.z));
            syncing_ = false;
        }
        const double planar = std::hypot(p.x, p.y);
        coords_->SetText(std::format("Радиус {:.2f} м    Азимут {:.1f}°",
                                     std::hypot(planar, p.z),
                                     std::atan2(p.x, p.y) * 180 / std::numbers::pi));
        view_->Invalidate();
    }

    void Enable(bool enabled) {
        view_->editable = enabled;
        for (auto& field : axes_) field->SetEnabled(enabled);
        for (auto& button : presets_) button->SetEnabled(enabled);
        for (auto& button : {stereo_, record_, add_}) button->SetEnabled(enabled);
        remove_->SetEnabled(enabled && keys_->GetSelectedIndex() >= 0);
        keys_->SetEnabled(enabled && keys_->GetSelectedIndex() >= 0);
    }

    void Select(int index) {
        view_->selected = index;
        clips_->SetSelectedIndex(index);
        auto* source = Selected();
        std::vector<std::string> options;
        if (source) {
            for (const auto& key : source->placement.keys) {
                auto [x, y, z] = key.position;
                options.push_back(
                    std::format("{:.2f} с     {:.1f}   {:.1f}   {:.1f}", key.time, x, y, z));
            }
            heading_->SetText(source->locked              ? "Дорожка заблокирована"
                              : source->placement.enabled ? "Позиция   /   метры"
                                                          : "Обычное стерео");
        } else
            heading_->SetText("Позиция   /   метры");
        int nearest = -1;
        if (!options.empty()) {
            const double time = source->Time(scene_.cursor);
            const auto& keys = source->placement.keys;
            const auto match =
                std::min_element(keys.begin(), keys.end(), [time](auto& a, auto& b) {
                    return std::abs(a.time - time) < std::abs(b.time - time);
                });
            nearest = static_cast<int>(match - keys.begin());
        }
        keys_->SetOptions(std::move(options));
        keys_->SetSelectedIndex(nearest);
        Enable(source && !source->locked && waiting_.empty());
        Position(source ? PositionAt(source->placement, source->Time(scene_.cursor))
                        : SpatialPoint{});
    }

    void Replace(Scene scene) {
        auto id = Selected() ? Selected()->id : "";
        scene_ = std::move(scene);
        view_->Cancel();
        int next = scene_.sources.empty() ? -1 : 0;
        std::vector<std::string> choices;
        for (const auto& s : scene_.sources) {
            if (s.id == id) next = int(choices.size());
            choices.push_back((s.locked              ? "▣  "
                               : s.placement.enabled ? "●  "
                                                     : "○  ") +
                              s.name);
        }
        clips_->SetOptions(std::move(choices));
        status_->SetText(scene_.status);
        clock_->SetText(std::format("Таймлайн   {:.3f} с", scene_.cursor));
        Select(next);
    }

    void Send() {
        if (!view_->editable || !Selected()) return;
        if (!client_) {
            Select(view_->selected);
            return;
        }
        waiting_ = std::format("{}-{}", GetCurrentProcessId(), ++sequence_);
        deadline_ = Clock::now() + std::chrono::seconds(5);
        client_->Submit(scene_, *Selected(), waiting_);
        Enable(false);
        status_->SetText("Применение в VideoEditor…");
    }

    void Commit(bool key = false) {
        auto* source = Selected();
        if (!source || !view_->editable) return;
        auto& placement = source->placement;
        auto& keys = placement.keys;
        if (key || record_->IsChecked() || !keys.empty()) {
            if (scene_.cursor < source->start ||
                scene_.cursor > source->start + source->duration) {
                status_->SetText("Установите курсор внутри клипа");
                Select(view_->selected);
                return;
            }
            double time = source->Time(scene_.cursor);
            auto it = std::find_if(keys.begin(), keys.end(), [time](const auto& k) {
                return std::abs(k.time - time) < .00001;
            });
            if (it != keys.end())
                it->position = view_->position;
            else if (keys.size() >= 1024) {
                status_->SetText("Достигнут предел в 1024 ключа");
                Select(view_->selected);
                return;
            } else {
                auto pos = std::lower_bound(keys.begin(), keys.end(), time,
                                            [](const auto& k, double t) { return k.time < t; });
                keys.insert(pos, SpatialKey{time, view_->position});
            }
        }
        placement.enabled = true;
        placement.position = view_->position;
        Send();
    }

   public:
    explicit Studio(bool demo) {
        title_ = Text("XER    /    SURROUND  3D");
        title_->SetStyleId("studio-title");
        status_ = Text("Подключение…", true);
        clock_ = Text("");
        heading_ = Text("Позиция   /   метры");
        coords_ = Text("", true);
        motion_ = Text("Траектория   /   время исходника");
        hint_ = Text(
            "ЛКМ   Перемещение       Shift   Высота       ПКМ   Орбита       Колесо   Масштаб  "
            "     Средняя   Панорама       Ctrl+Z   в VideoEditor",
            true);
        AddChild(view_);
        AddChild(clips_);
        AddChild(keys_);
        clips_->SetPlaceholder("Источники VideoEditor");
        keys_->SetPlaceholder("Нет ключей");
        clips_->SetOnChanged([this](int i) { Select(i); });
        view_->select = [this](int i) { Select(i); };
        view_->change = [this](SpatialPoint p) { Position(p); };
        view_->commit = [this] { Commit(); };

        cameras_ = {Action("Орбита", [this] { view_->View(28, 32); }),
                    Action("Сверху", [this] { view_->View(0, 90); }),
                    Action("Спереди", [this] { view_->View(0, 0); }),
                    Action("Справа", [this] { view_->View(90, 0); }),
                    Action("К источнику", [this] { view_->Focus(); })};
        snap_ = Action("Шаг 0,25 м", [] {});
        snap_->SetTooltip("При перемещении округлять координаты до 25 см");
        snap_->SetCheckable(true);
        snap_->SetOnCheckedChanged([this](bool on) { view_->snap = on; });
        cameras_.push_back(snap_);

        const char* names[] = {"X    Вправо", "Y    Вперёд", "Z    Вверх"};
        for (int i = 0; i < 3; ++i) {
            axisNames_[i] = Text(names[i]);
            auto& field = axes_[i];
            field = W::ScrubNumberField::Create();
            field->SetRange(-50, 50);
            field->SetStep(.1f);
            field->SetSmallStep(.01f);
            field->SetLargeStep(1);
            field->SetFormat("%.2f");
            field->SetUnit(" м");
            field->SetTooltip(
                "Перетащите число или введите значение. Alt — точнее, Shift — крупнее.");
            field->SetOnValueChange([this](float) {
                if (syncing_) return;
                Position({axes_[0]->Value(), axes_[1]->Value(), axes_[2]->Value()}, false);
            });
            field->SetOnValueCommitted([this](float) { Commit(); });
            AddChild(field);
        }
        auto preset = [this](std::string name, SpatialPoint p) {
            return Action(name, [this, p] {
                Position(p);
                Commit();
            });
        };
        presets_ = {preset("Лево", {-2, 0, 0}),  preset("Центр", {0, 1, 0}),
                    preset("Право", {2, 0, 0}),  preset("Сзади", {0, -2, 0}),
                    preset("Сверху", {0, 0, 2}), preset("Вперёд", {0, 2, 0})};
        stereo_ = Action("Вернуть обычное стерео", [this] {
            if (view_->editable && Selected()) {
                Selected()->placement.enabled = false;
                Send();
            }
        });
        record_ = Action("Запись ключей", [] {});
        record_->SetTooltip("Создавать ключ при изменении позиции внутри клипа");
        record_->SetCheckable(true);
        add_ = Action(
            "Добавить ключ в позиции курсора", [this] { Commit(true); },
            W::ButtonStyle::Primary);
        remove_ = Action("Удалить выбранный ключ", [this] {
            if (!Selected() || !view_->editable) return;
            auto& keys = Selected()->placement.keys;
            int index = keys_->GetSelectedIndex();
            if (index < 0 || index >= int(keys.size())) return;
            keys.erase(keys.begin() + index);
            Send();
        });
        if (demo)
            Replace(Example());
        else {
            Enable(false);
            client_ = std::make_unique<Client>();
        }
    }

    void Refresh() {
        Scene incoming;
        if (!client_ || !client_->Poll(incoming)) return;
        if (!waiting_.empty()) {
            bool matched = incoming.ack == waiting_;
            if (!matched && incoming.session == scene_.session && Clock::now() < deadline_)
                return;
            if (!incoming.session.empty())
                incoming.status = matched && incoming.result == "ok"
                                      ? "Применено   /   сохраните проект в VideoEditor"
                                      : "Правка не подтверждена";
            waiting_.clear();
            Replace(std::move(incoming));
        } else if (incoming.session != scene_.session || incoming.revision != scene_.revision ||
                   incoming.status != scene_.status) {
            Replace(std::move(incoming));
        } else if (scene_.cursor != incoming.cursor && !view_->Moving() && !Editing()) {
            scene_.cursor = incoming.cursor;
            clock_->SetText(std::format("Таймлайн   {:.3f} с", scene_.cursor));
            if (auto* s = Selected())
                Position(PositionAt(s->placement, s->Time(scene_.cursor)));
        }
    }

    bool TestGesture(W::WidgetTree& tree) {
        // Focus the active source and drag it up by exactly one metre.
        const auto b = view_->GetBounds();
        W::Event e;
        e.position = {b.x + b.width / 2, b.y + b.height / 2};
        e.mouse_button = W::MouseButton::Left;
        e.type = W::Event::Type::MouseDown;
        tree.HandleEvent(e);
        if (!view_->Moving()) return false;
        e.is_shift = true;
        e.position.y -= b.width / 16;
        e.type = W::Event::Type::MouseMove;
        tree.HandleEvent(e);
        e.type = W::Event::Type::MouseUp;
        tree.HandleEvent(e);
        const auto& keys = scene_.sources.front().placement.keys;
        return !view_->Moving() && keys.size() == 3 && keys[1].position.z == 2 &&
               axes_[2]->Value() == 2;
    }

    void FocusForTest() {
        view_->View(0, 0);
        TickTree(0.3);
        view_->Focus();
    }

    Size GetMinSize() const override {
        return {960, 630};
    }
    Size GetPreferredSize() const override {
        return {1280, 770};
    }
    Size GetMaxSize() const override {
        return {10000, 10000};
    }
    bool HandleEvent(const W::Event&) override {
        return false;
    }
    void Render(UI::Rendering::Renderer&, const UI::Theme::Tokens&) override {}

    void Layout(const Rect& b) override {
        SetBounds(b);
        using UI::Layout::DistributeRow;
        auto header = DistributeRow({b.x + 16, b.y + 10, b.width - 32, 30}, {230, 300, 164},
                                    {0, 1, 0}, 12);
        title_->Layout(header[0]);
        status_->Layout(header[1]);
        clock_->Layout(header[2]);
        const float right = b.Right() - 306;
        const float width = right - b.x - 32;
        auto controls = DistributeRow({b.x + 16, b.y + 50, width, 34}, {68, 68, 78, 70, 92, 88},
                                      {1, 1, 1, 1, 1, 1}, 5);
        for (size_t i = 0; i < cameras_.size(); ++i) cameras_[i]->Layout(controls[i]);
        view_->Layout({b.x + 16, b.y + 96, width, b.height - 150});
        hint_->Layout({b.x + 16, b.Bottom() - 43, b.width - 32, 30});
        auto row = [&](float y, float h = 32) { return Rect{right, b.y + y, 290, h}; };
        clips_->Layout(row(50, 34));
        heading_->Layout(row(95));
        for (int i = 0; i < 3; ++i) {
            auto pair = DistributeRow(row(132 + i * 38), {98, 144}, {0, 1}, 6);
            axisNames_[i]->Layout(pair[0]);
            axes_[i]->Layout(pair[1]);
        }
        coords_->Layout(row(245));
        for (int i = 0; i < 2; ++i) {
            auto cells = DistributeRow(row(282 + i * 37), {75, 75, 75}, {1, 1, 1}, 5);
            for (int j = 0; j < 3; ++j) presets_[3 * i + j]->Layout(cells[j]);
        }
        stereo_->Layout(row(360));
        motion_->Layout(row(402));
        record_->Layout(row(437));
        add_->Layout(row(475));
        keys_->Layout(row(513));
        remove_->Layout(row(551));
    }
};

constexpr auto css = R"CSS(
#studio-title { font-size: 17px; font-weight: 600; color: #5de0be; }
)CSS";

int SelfTest(bool capture) {
    UI::Rendering::Windows::SoftwareRenderer renderer(nullptr);
    auto panel = std::make_shared<Studio>(true);
    W::WidgetTree tree;
    tree.SetRoot(panel);
    tree.SetStyleSheet(css);
    UI::Theme::Provider theme;
    theme.SetVariant(UI::Theme::Variant::Dark);
    renderer.SetClearColor(theme.GetTokens().background);
    for (unsigned dpi : {144u, 96u}) {
        renderer.SetDpi(dpi);
        tree.Layout({0, 0, 1280, 760}, theme.GetTokens());
        tree.Render(renderer, theme.GetTokens());
        if (!renderer.Pixels() || renderer.PixelWidth() != int(1280 * dpi / 96)) return 2;
    }
    if (capture) {
        std::ofstream out("Surround3DStudio.bgra", std::ios::binary);
        out.write(reinterpret_cast<const char*>(renderer.Pixels()), 1280 * 760 * 4);
        if (!out) return 3;
    }
    panel->FocusForTest();
    tree.Render(renderer, theme.GetTokens());
    return panel->TestGesture(tree) ? 0 : 4;
}
}  // namespace

int Run(std::wstring_view args) {
    if (args == L"--probe") return Probe();
    if (args == L"--self-test" || args == L"--snapshot") return SelfTest(args == L"--snapshot");
    // One live studio owns the /xer/studio role. Demo and probe are independent.
    struct Instance {
        HANDLE handle;
        ~Instance() {
            if (handle) CloseHandle(handle);
        }
    };
    Instance instance{args == L"--demo"
                          ? nullptr
                          : CreateMutexW(nullptr, FALSE, L"Local\\XER.Surround3DStudio.v2")};
    if (instance.handle && GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    auto& app = UI::Core::Application::Instance();
    app.SetRenderWorkerCount(0);
    if (!app.Initialize()) return 1;
    app.SetAppName("Surround 3D Studio");
    int result = 1;
    {
        auto panel = std::make_shared<Studio>(args == L"--demo");
        UI::Core::Window window;
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const auto dpi = GetDpiForSystem();
        const int width = std::clamp(MulDiv(work.right - work.left, 96, dpi) - 24, 960, 1280);
        const int height = std::clamp(MulDiv(work.bottom - work.top, 96, dpi) - 48, 630, 760);
        if (window.Create("XER  /  Surround 3D Studio", width, height)) {
            window.SetTheme(UI::Theme::Variant::Dark);
            window.SetSizeLimits(960, 630, 0, 0);
            window.SetContent(panel);
            window.SetStyleSheet(css);
            window.SetFrameCallback(
                [panel, previous = Clock::now()]() mutable {
                    const auto now = Clock::now();
                    panel->TickTree(std::chrono::duration<double>(now - previous).count());
                    previous = now;
                    panel->Refresh();
                },
                16);
            window.Show();
            result = app.Run();
        }
    }
    app.Shutdown();
    return result;
}
}  // namespace XER::Surround

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    auto hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = XER::Surround::Run(args);
    if (SUCCEEDED(hr)) CoUninitialize();
    return result;
}
