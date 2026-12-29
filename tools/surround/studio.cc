#include <windows.h>
#include <objbase.h>
#include "monitor.h"
#include "ui2/file_dialogs.h"
#include "ui/widgets/slider.h"
#include "ui/widgets/progress.h"
#include <future>
#include <deque>
#include "ui/core/ui_events.h"
#include <filesystem>
#include <sstream>
#include "helper/path_utils.h"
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
    Session session_;
    Scene& scene_ = session_.scene;
    Scene local_;
    std::shared_ptr<Monitor> monitor_ = std::make_shared<Monitor>(scene_);
    bool linked_ = false, demo_ = false, playing_ = false, autoLink_ = true;
    Preview preview_;
    Buffer rendered_;
    Clock::time_point started_, tick_;
    enum class Task { Load, Open, Render, Export };
    Task task_ = Task::Load;
    struct Result {
        Session session;
        Buffer mix;
    };
    Job job_;
    std::future<Result> future_;
    Button load_, save_, open_, render_, cancel_, export_, play_, pause_, stop_, reset_, mode_,
        orbitTab_, xyzTab_, direction_, apply_, removeTrack_;
    Field intensity_, volume_, orbitFields_[8];
    Label orbitLabels_[8], gain_, effect_, warning_;
    std::shared_ptr<W::Progress> progress_ = std::make_shared<W::Progress>();
    std::shared_ptr<W::Slider> seek_ = std::make_shared<W::Slider>();
    std::shared_ptr<W::Select> format_, rate_, bits_;
    bool orbitMode_ = false, clockwise_ = true, seekSync_ = false;
    struct Edit {
        Session project;
        int selected;
    };
    std::deque<Edit> past_, futureEdits_;
    Button undo_, redo_;

    // PCM is immutable and shared by snapshots. The history owns only the
    // routing, automation and mix settings for each revision.
    void Checkpoint() {
        if (linked_) return;
        if (past_.size() == 24) past_.pop_front();
        past_.push_back({session_, view_->selected});
        futureEdits_.clear();
    }

    void StepHistory(bool redo) {
        auto& from = redo ? futureEdits_ : past_;
        auto& to = redo ? past_ : futureEdits_;
        if (Busy() || linked_ || from.empty()) return;
        Pause();
        autoLink_ = false;
        to.push_back({std::move(session_), view_->selected});
        auto previous = std::move(from.back());
        from.pop_back();
        session_.volume = previous.project.volume;
        session_.intensity = previous.project.intensity;
        volume_->SetValue(float(session_.volume));
        intensity_->SetValue(float(session_.intensity));
        Replace(std::move(previous.project.scene));
        Select(previous.selected);
        Time(scene_.cursor);
        Changed();
        Error(redo ? "Правка повторена" : "Правка отменена");
    }

    bool Busy() const {
        return future_.valid();
    }
    void Error(std::string text) {
        status_->SetText(std::move(text));
    }

    void Controls() {
        bool idle = !Busy();
        undo_->SetEnabled(idle && !linked_ && !past_.empty());
        redo_->SetEnabled(idle && !linked_ && !futureEdits_.empty());
        bool has = session_.Frames() > 0 && !linked_;
        for (auto& b : {load_, open_, mode_}) b->SetEnabled(idle);
        for (auto& b : {save_, render_, removeTrack_}) b->SetEnabled(idle && has);
        for (auto& b : {play_, pause_, stop_, reset_})
            b->SetEnabled(idle && (has || demo_) && !linked_);
        export_->SetEnabled(idle && rendered_ && has);
        cancel_->SetEnabled(!idle);
        seek_->SetEnabled(idle && !linked_ && (has || demo_));
        intensity_->SetEnabled(idle && !linked_);
        volume_->SetEnabled(idle && !linked_);
        mode_->SetText(linked_ ? "К студии" : "VideoEditor");
        monitor_->linked = linked_;
        monitor_->Invalidate();
        if (auto* source = Selected())
            Enable(idle && !source->locked && waiting_.empty());
        else
            Enable(false);
    }

    void Pause() {
        preview_.Stop();
        playing_ = false;
        if (!demo_) monitor_->signal = {};
        monitor_->Invalidate();
    }

    void Changed() {
        Pause();
        rendered_.reset();
        progress_->SetValue(0);
        Controls();
    }

    double Duration() const {
        return demo_ ? 10 : double(session_.Frames()) / kRate;
    }

    void Time(double time) {
        scene_.cursor = std::clamp(time, 0., Duration());
        auto ms = int(scene_.cursor * 1000);
        clock_->SetText(
            std::format("{:02}:{:02}.{:03}", ms / 60000, ms / 1000 % 60, ms % 1000));
        seekSync_ = true;
        seek_->SetValue(float(scene_.cursor / std::max(.001, Duration())));
        seekSync_ = false;
        if (auto* s = Selected(); s && !view_->Moving() && !Editing())
            Position(PositionAt(s->placement, s->Time(scene_.cursor)));
    }

    void Play() {
        if (playing_ || Busy() || linked_) return;
        if (scene_.cursor >= Duration()) Time(0);
        try {
            if (!demo_) preview_.Start(session_, scene_.cursor, rendered_);
            playing_ = true;
            tick_ = Clock::now();
            Error(demo_       ? "Демо • без звука"
                  : rendered_ ? "Прослушивание рендера"
                              : "Прослушивание • бинауральное стерео");
        } catch (const std::exception& e) {
            Pause();
            Error(e.what());
        }
    }

    void Switch(bool linked) {
        if (Busy() || !waiting_.empty()) return;
        autoLink_ = false;
        if (linked_ == linked) return;
        Pause();
        linked_ = linked;
        if (linked) {
            local_ = std::move(scene_);
            Scene empty;
            empty.status = "В VideoEditor откройте File → Surround 3D Studio";
            Replace(std::move(empty));
        } else {
            Replace(std::move(local_));
            Time(scene_.cursor);
        }
        Controls();
    }

    void Begin(Task task, std::string path) {
        if (Busy() || !waiting_.empty() || (path.empty() && task != Task::Render)) return;
        if (task == Task::Load || task == Task::Open) Switch(false);
        Pause();
        autoLink_ = false;
        job_.cancel = false;
        job_.fraction = 0;
        task_ = task;
        started_ = Clock::now();
        progress_->SetValue(0);
        Error(task == Task::Render   ? "Рендер…"
              : task == Task::Export ? "Экспорт…"
                                     : "Загрузка аудио…");
        const Output format{rate_->GetSelectedIndex() == 0   ? 44100
                            : rate_->GetSelectedIndex() == 1 ? 48000
                                                             : 96000,
                            bits_->GetSelectedIndex() == 0 ? 16 : 24,
                            format_->GetSelectedIndex() == 1};
        Session snapshot = demo_ ? Session{} : session_;
        future_ = std::async(std::launch::async, [this, task, path, format, mix = rendered_,
                                                  snapshot = std::move(snapshot)]() mutable {
            Result result;
            if (task == Task::Open) result.session = Open(path, job_);
            if (task == Task::Load) {
                std::istringstream files(path);
                for (std::string file; std::getline(files, file);)
                    if (!file.empty()) Import(snapshot, file, job_);
                result.session = std::move(snapshot);
            }
            if (task == Task::Render) result.mix = RenderAudio(snapshot, job_);
            if (task == Task::Export) Export(mix, path, format, job_);
            return result;
        });
        Controls();
    }

    void UpdateJob() {
        if (future_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) {
            if (task_ == Task::Render) {
                auto f = job_.fraction.load();
                double elapsed = std::chrono::duration<double>(Clock::now() - started_).count();
                progress_->SetValue(float(f));
                Error(std::format("Рендер {:.0f}%   •   осталось {:.1f} с", f * 100,
                                  f > 0 ? elapsed * (1 - f) / f : 0));
                std::lock_guard lock(job_.mutex);
                monitor_->signal = job_.levels;
                monitor_->Invalidate();
            }
            return;
        }
        try {
            auto result = future_.get();
            if (task_ == Task::Render) {
                rendered_ = result.mix;
                Time(0);
                progress_->SetValue(1);
                Error("Готово • выберите формат и нажмите «Экспортировать аудио»");
            } else if (task_ == Task::Export)
                Error("Стереофайл сохранён");
            else {
                if (task_ == Task::Open || demo_) {
                    past_.clear();
                    futureEdits_.clear();
                } else
                    Checkpoint();
                demo_ = monitor_->demo = false;
                Changed();
                session_.intensity = result.session.intensity;
                session_.volume = result.session.volume;
                intensity_->SetValue(float(session_.intensity));
                volume_->SetValue(float(session_.volume));
                Replace(std::move(result.session.scene));
                Select(int(scene_.sources.size()) - 1);
                Time(0);
                Error("Дорожки добавлены на карту • ЛКМ — позиция, Shift — высота");
            }
        } catch (const std::exception& e) {
            Error(e.what());
            progress_->SetValue(rendered_ ? 1 : 0);
        }
        monitor_->signal = {};
        Controls();
    }

    void Transport() {
        if (Busy()) {
            UpdateJob();
            return;
        }
        if (!playing_) return;
        try {
            double cursor = scene_.cursor;
            if (demo_) {
                auto now = Clock::now();
                cursor += std::chrono::duration<double>(now - tick_).count();
                tick_ = now;
            } else if (!preview_.Update(cursor, monitor_->signal))
                cursor = Duration();
            Time(cursor);
            monitor_->Invalidate();
            if (cursor >= Duration()) {
                Pause();
                Error("Воспроизведение завершено");
            }
        } catch (const std::exception& e) {
            Pause();
            Error(e.what());
        }
    }

    void DeleteTrack() {
        if (!Selected() || linked_ || Busy()) return;
        Checkpoint();
        Changed();
        int index = view_->selected;
        scene_.sources.erase(scene_.sources.begin() + index);
        const unsigned low = (1u << index) - 1;
        for (size_t i = 0; i < scene_.sources.size(); ++i) {
            auto& s = scene_.sources[i];
            s.routes = (s.routes & low) | ((s.routes >> (index + 1)) << index);
            s.id = std::to_string(i + 1);
        }
        Scene next = std::move(scene_);
        Replace(std::move(next));
        Time(0);
        Controls();
    }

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
        enabled = enabled && !Busy();
        for (auto& f : orbitFields_) f->SetEnabled(enabled);
        apply_->SetEnabled(enabled);
        direction_->SetEnabled(enabled);
        view_->editable = enabled;
        for (auto& field : axes_) field->SetEnabled(enabled);
        for (auto& button : presets_) button->SetEnabled(enabled);
        for (auto& button : {stereo_, record_, add_}) button->SetEnabled(enabled);
        remove_->SetEnabled(enabled && keys_->GetSelectedIndex() >= 0);
        keys_->SetEnabled(enabled && keys_->GetSelectedIndex() >= 0);
    }

    void Select(int index) {
        view_->selected = monitor_->selected = index;
        monitor_->Invalidate();
        if (Selected()) OrbitFields(Selected()->orbit);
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
        if (!linked_) {
            Changed();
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
            if (it == keys.end() && keys.size() >= 1024) {
                status_->SetText("Достигнут предел в 1024 ключа");
                Select(view_->selected);
                return;
            }
            Checkpoint();
            if (it != keys.end())
                it->position = view_->position;
            else {
                auto pos = std::lower_bound(keys.begin(), keys.end(), time,
                                            [](const auto& k, double t) { return k.time < t; });
                keys.insert(pos, SpatialKey{time, view_->position});
            }
        } else
            Checkpoint();
        source->orbit.active = false;
        placement.enabled = true;
        placement.position = view_->position;
        Send();
    }

    Field Number(float lo, float hi, float value, float step) {
        auto field = W::ScrubNumberField::Create();
        field->SetRange(lo, hi);
        field->SetStep(step);
        field->SetSmallStep(step * .1f);
        field->SetLargeStep(step * 10);
        field->SetFormat(step == 1 ? "%.0f" : "%.2f");
        field->SetValue(value);
        AddChild(field);
        return field;
    }

    void SetOrbitTab(bool orbit) {
        orbitMode_ = orbit;
        xyzTab_->SetStyle(!orbit ? W::ButtonStyle::Primary : W::ButtonStyle::Secondary);
        orbitTab_->SetStyle(orbit ? W::ButtonStyle::Primary : W::ButtonStyle::Secondary);
        for (auto& f : orbitFields_) f->SetVisible(orbit);
        for (auto& l : orbitLabels_) l->SetVisible(orbit);
        direction_->SetVisible(orbit);
        apply_->SetVisible(orbit);
        for (auto& f : axes_) f->SetVisible(!orbit);
        for (auto& l : axisNames_) l->SetVisible(!orbit);
        for (auto& b : presets_) b->SetVisible(!orbit);
        for (auto& b : {stereo_, record_, add_, remove_}) b->SetVisible(!orbit);
        keys_->SetVisible(!orbit);
        coords_->SetVisible(!orbit);
        heading_->SetVisible(!orbit);
        Invalidate();
    }

    void OrbitFields(const Orbit& o) {
        int i = 0;
        for (double value : {o.x, o.y, o.z, o.radius, o.height, o.rpm, o.duration, o.smooth})
            orbitFields_[i++]->SetValue(float(value));
        clockwise_ = o.clockwise;
        direction_->SetText(clockwise_ ? "По часовой" : "Против часовой");
    }

    void OrbitCommit() {
        auto* s = Selected();
        if (!s || !view_->editable) return;
        auto next = *s;
        auto& o = next.orbit;
        int i = 0;
        for (double* p :
             {&o.x, &o.y, &o.z, &o.radius, &o.height, &o.rpm, &o.duration, &o.smooth})
            *p = orbitFields_[i++]->Value();
        o.clockwise = clockwise_;
        if (o.duration > s->duration + .0001) {
            Error(
                std::format("Длительность орбиты должна быть не более {:.2f} с", s->duration));
            return;
        }
        try {
            ApplyOrbit(next);
            Checkpoint();
            *s = std::move(next);
            view_->RevealOrbit();
            if (!linked_) Time(0);
            Send();
            if (!linked_) Error("Орбита применена • нажмите «Пуск»");
        } catch (const std::exception& e) {
            Error(e.what());
        }
    }

    void SaveProject() {
        auto path = Ui2::PickSaveFile("Сохранить проект", {{"Surround 3D", "*.xerspace"}},
                                      "Scene.xerspace", "xerspace");
        if (path.empty()) return;
        if (!path.ends_with(".xerspace")) {
            Error("Выберите расширение .xerspace");
            return;
        }
        try {
            Save(session_, path);
            Error("Проект сохранён • аудио связано по пути");
        } catch (const std::exception& e) {
            Error(e.what());
        }
    }

    void BuildTools() {
        monitor_->route = [this](int track, int node) {
            if (Busy() || node >= int(scene_.sources.size()) ||
                track >= int(scene_.sources.size()))
                return;
            if (!linked_) {
                Checkpoint();
                Changed();
                auto& routes = scene_.sources[track].routes;
                routes ^= 1u << node;
                Error(std::format("Вход {:02} → точка {:02}   •   {}", track + 1, node + 1,
                                  routes & (1u << node) ? "включено" : "выключено"));
            }
            Select(node);
        };
        monitor_->drop = [this](auto paths) { Begin(Task::Load, paths); };
        load_ = Action(
            "Загрузить аудио",
            [this] {
                Begin(Task::Load,
                      Ui2::PickOpenFile(
                          "Загрузить аудио",
                          {{"Аудио", "*.wav;*.flac;*.mp3;*.aac;*.ogg;*.m4a;*.opus;*.aiff"}}));
            },
            W::ButtonStyle::Primary);
        load_->SetStyleId("load");
        save_ = Action("Сохранить проект", [this] { SaveProject(); });
        open_ = Action("Открыть", [this] {
            Begin(Task::Open,
                  Ui2::PickOpenFile("Открыть проект", {{"Surround 3D", "*.xerspace"}}));
        });
        removeTrack_ = Action("Убрать", [this] { DeleteTrack(); });
        removeTrack_->SetTooltip("Убрать выбранную дорожку и её точку из локального проекта");
        undo_ = Action("Назад", [this] { StepHistory(false); });
        redo_ = Action("Вперёд", [this] { StepHistory(true); });
        undo_->SetTooltip("Отменить правку • Ctrl+Z");
        redo_->SetTooltip("Повторить правку • Ctrl+Y");
        mode_ = Action("VideoEditor", [this] { Switch(!linked_); });
        play_ = Action("Пуск", [this] { Play(); });
        play_->SetStyleId("play");
        play_->SetTooltip("Прослушать микс и воспроизвести движение");
        pause_ = Action("Пауза", [this] {
            Pause();
            Error("Пауза");
        });
        stop_ = Action("Стоп", [this] {
            Pause();
            Time(0);
            Error("Воспроизведение остановлено");
        });
        reset_ = Action("Сброс", [this] {
            Pause();
            Time(0);
            if (Selected() && Selected()->orbit.active) {
                auto& s = *Selected();
                Checkpoint();
                s.placement.keys.clear();
                s.orbit.active = false;
                Send();
            }
            OrbitFields(Orbit{});
            Error("Анимация сброшена");
        });
        reset_->SetTooltip("Вернуть курсор в начало и удалить орбиту выбранной точки");
        gain_ = Text("Уровень", true);
        effect_ = Text("8D", true);
        volume_ = Number(0, 100, 80, 1);
        intensity_ = Number(0, 100, 85, 1);
        volume_->SetUnit("%");
        intensity_->SetUnit("%");
        intensity_->SetTooltip(
            "0% — исходное стерео, 100% — полностью пространственный сигнал");
        volume_->SetOnValueCommitted([this](float v) {
            Checkpoint();
            Changed();
            session_.volume = v;
        });
        intensity_->SetOnValueCommitted([this](float v) {
            Checkpoint();
            Changed();
            session_.intensity = v;
        });
        render_ = Action("Рендер", [this] { Begin(Task::Render, ""); });
        render_->SetStyleId("render");
        cancel_ = Action("Отмена", [this] { job_.cancel = true; });
        auto select = [&](std::vector<std::string> options, int i) {
            auto field = std::make_shared<W::Select>(options, i);
            AddChild(field);
            return field;
        };
        format_ = select({"WAV", "FLAC"}, 0);
        rate_ = select({"44,1 кГц", "48 кГц", "96 кГц"}, 1);
        bits_ = select({"16 бит", "24 бит"}, 1);
        export_ = Action(
            "Экспортировать аудио",
            [this] {
                std::string ext = format_->GetSelectedIndex() == 0 ? "wav" : "flac";
                auto path = Ui2::PickSaveFile("Экспорт стерео", {{"Стерео", "*." + ext}},
                                              "Surround-8D." + ext, ext);
                if (!path.empty() && !path.ends_with("." + ext)) {
                    Error("Расширение файла не совпадает с форматом");
                    return;
                }
                for (const auto& source : scene_.sources) {
                    std::error_code ec;
                    if (std::filesystem::equivalent(XER::Helper::Path::FromUtf8(path),
                                                    XER::Helper::Path::FromUtf8(source.path),
                                                    ec)) {
                        Error("Выберите имя, отличное от исходного аудиофайла");
                        return;
                    }
                }
                Begin(Task::Export, path);
            },
            W::ButtonStyle::Primary);
        AddChild(progress_);
        AddChild(seek_);
        seek_->SetOnValueChanged([this](float v) {
            if (!seekSync_ && !linked_) {
                Pause();
                Time(v * Duration());
            }
        });
        xyzTab_ = Action("Позиция XYZ", [this] { SetOrbitTab(false); });
        orbitTab_ = Action("Орбита", [this] { SetOrbitTab(true); });
        const char* labels[] = {"Центр X, м",      "Центр Y, м",  "Центр Z, м",
                                "Радиус, м",       "Высота, м",   "Скорость, об/мин",
                                "Длительность, с", "Плавность, %"};
        const float lo[] = {-50, -50, -50, .01f, -50, .01f, .01f, 0};
        const float hi[] = {50, 50, 50, 50, 50, 120, 1800, 100};
        for (int i = 0; i < 8; ++i) {
            orbitLabels_[i] = Text(labels[i], true);
            orbitFields_[i] = Number(lo[i], hi[i], 0, i == 7 ? 1 : .1f);
        }
        direction_ = Action("По часовой", [this] {
            clockwise_ = !clockwise_;
            direction_->SetText(clockwise_ ? "По часовой" : "Против часовой");
        });
        apply_ = Action("Применить", [this] { OrbitCommit(); }, W::ButtonStyle::Primary);
        apply_->SetTooltip("Заменить ключи выбранной точки траекторией орбиты");
        OrbitFields(Orbit{});
        SetOrbitTab(false);
        warning_ = Text(
            "8D — стерео для наушников. Восприятие пространства зависит от наушников и "
            "индивидуального слуха.",
            true);
    }

   public:
    ~Studio() override {
        job_.cancel = true;
        if (future_.valid()) future_.wait();
    }
    explicit Studio(bool demo) {
        demo_ = monitor_->demo = demo;
        AddChild(monitor_);
        title_ = Text("XER    /    SURROUND  3D");
        title_->SetStyleId("studio-title");
        status_ = Text("Подключение…", true);
        clock_ = Text("");
        heading_ = Text("Позиция   /   метры");
        coords_ = Text("", true);
        motion_ = Text("Траектория   /   время исходника");
        hint_ =
            Text("ЛКМ  Позиция     Shift  Высота     ПКМ  Орбита     Колесо  Масштаб", true);
        motion_->SetText("Прослушивание");
        clock_->SetStyleId("clock");
        status_->SetStyleId("status");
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
                    Action("Фокус", [this] { view_->Focus(); })};
        snap_ = Action("Сетка", [] {});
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
                Checkpoint();
                Selected()->placement.enabled = false;
                Send();
            }
        });
        record_ = Action("Запись ключей", [] {});
        record_->SetTooltip("Создавать ключ при изменении позиции внутри клипа");
        record_->SetCheckable(true);
        add_ = Action("+ Ключ", [this] { Commit(true); }, W::ButtonStyle::Primary);
        remove_ = Action("Удалить", [this] {
            if (!Selected() || !view_->editable) return;
            auto& keys = Selected()->placement.keys;
            int index = keys_->GetSelectedIndex();
            if (index < 0 || index >= int(keys.size())) return;
            Checkpoint();
            Selected()->orbit.active = false;
            keys.erase(keys.begin() + index);
            Send();
        });
        BuildTools();
        if (demo) {
            auto scene = Example();
            for (int i = 0; i < 16; ++i) {
                if (i >= 4) {
                    Source s;
                    s.name = std::format("A{}   Позиция", i + 1);
                    s.id = std::to_string(i + 1);
                    s.placement.enabled = true;
                    double a = 2 * std::numbers::pi * (i - 4) / 12;
                    s.placement.position = {4.3 * std::sin(a), 3.5 * std::cos(a),
                                            .4 + 1.2 * (i % 3)};
                    scene.sources.push_back(s);
                }
                scene.sources[i].routes = (1u << i) | (1u << ((i * 5 + 3) % 16));
                monitor_->signal.peaks[i] = std::pow(10.f, (-7.f - (i * 11) % 29) / 20);
            }
            monitor_->signal.left = .62;
            monitor_->signal.right = .54;
            monitor_->signal.rms = .25;
            Replace(std::move(scene));
        } else {
            client_ = std::make_unique<Client>();
            Error("Загрузите аудио или откройте сцену из VideoEditor");
        }
        Time(scene_.cursor);
        Controls();
    }

    void Refresh() {
        Transport();
        Scene incoming;
        if (!client_ || !client_->Poll(incoming)) return;
        if (!linked_) {
            if (!autoLink_ || incoming.session.empty() || Busy()) return;
            Switch(true);
        }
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

    std::shared_ptr<UI::Core::UiEventBus> Events() {
        auto bus = std::make_shared<UI::Core::UiEventBus>();
        bus->AddEventFilter([this](W::Event& e) {
            using Key = W::KeyCode;
            if (e.type != W::Event::Type::KeyDown || linked_ || Busy() || Editing())
                return true;
            for (auto& field : orbitFields_)
                if (field->IsEditing()) return true;
            if (volume_->IsEditing() || intensity_->IsEditing()) return true;
            if (e.is_ctrl && e.key == Key::Z)
                StepHistory(e.is_shift);
            else if (e.is_ctrl && e.key == Key::Y)
                StepHistory(true);
            else if (e.is_ctrl && e.key == Key::S && save_->IsEnabled())
                SaveProject();
            else if (e.key == Key::Space && play_->IsEnabled()) {
                if (playing_)
                    Pause();
                else
                    Play();
            } else
                return true;
            return false;
        });
        return bus;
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
        e.position.y -= std::min(b.width, b.height * 1.39f) / 16;
        e.type = W::Event::Type::MouseMove;
        tree.HandleEvent(e);
        e.type = W::Event::Type::MouseUp;
        tree.HandleEvent(e);
        const auto& keys = scene_.sources.front().placement.keys;
        return !view_->Moving() && keys.size() == 3 &&
               std::abs(keys[1].position.z - 2) < .0001 &&
               std::abs(axes_[2]->Value() - 2) < .0001;
    }

    bool TestOrbit(W::WidgetTree& tree) {
        auto click = [&](const Button& button) {
            auto b = button->GetBounds();
            W::Event e;
            e.type = W::Event::Type::Click;
            e.mouse_button = W::MouseButton::Left;
            e.position = {b.x + b.width / 2, b.y + b.height / 2};
            tree.HandleEvent(e);
        };
        click(orbitTab_);
        if (!orbitMode_ || !apply_->IsVisible()) return false;
        click(apply_);
        if (!Selected() || !Selected()->orbit.active) return false;
        click(undo_);
        if (!Selected() || Selected()->orbit.active || Selected()->placement.keys.size() != 3)
            return false;
        click(redo_);
        TickTree(.4);
        Time(2.5);
        return Selected() && Selected()->orbit.active &&
               Selected()->placement.keys.size() == 65;
    }

    bool TestDrop(W::WidgetTree& tree) {
        auto drop = Panels::Place(GetBounds()).drop;
        W::Event e;
        e.type = W::Event::Type::FileDrop;
        e.position = {drop.x + 24, drop.y + 22};
        e.text = XER::Helper::Path::ToUtf8(std::filesystem::absolute("input.wav"));
        if (!tree.HandleEvent(e) || !Busy()) return false;
        future_.wait();
        UpdateJob();
        if (!Selected() || !Selected()->audio || !render_->IsEnabled()) return false;
        Begin(Task::Render, "");
        future_.wait();
        UpdateJob();
        return rendered_ && export_->IsEnabled();
    }

    void FocusForTest() {
        view_->View(0, 0);
        TickTree(0.3);
        view_->Focus();
    }

    Size GetMinSize() const override {
        return {1100, 736};
    }
    Size GetPreferredSize() const override {
        return {1280, 770};
    }
    Size GetMaxSize() const override {
        return {10000, 10000};
    }
    bool HandleEvent(const W::Event& event) override {
        if (event.type == W::Event::Type::FileDrop) {
            Begin(Task::Load, event.text);
            return true;
        }
        return false;
    }
    void Render(UI::Rendering::Renderer&, const UI::Theme::Tokens&) override {}

    void Layout(const Rect& b) override {
        SetBounds(b);
        monitor_->Layout(b);
        auto p = Panels::Place(b);
        using UI::Layout::DistributeRow;
        auto top = DistributeRow({b.x + 12, b.y + 12, b.width - 24, 35},
                                 {180, 98, 64, 64, 60, 66, 244, 64, 72, 25, 72},
                                 {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0}, 7);
        int n = 0;
        title_->Layout(top[n++]);
        for (auto& control : {mode_, play_, pause_, stop_, reset_}) control->Layout(top[n++]);
        auto timeControls = DistributeRow(top[n++], {104, 62, 68}, {1, 0, 0}, 5);
        clock_->Layout(timeControls[0]);
        undo_->Layout(timeControls[1]);
        redo_->Layout(timeControls[2]);
        gain_->Layout(top[n++]);
        volume_->Layout(top[n++]);
        effect_->Layout(top[n++]);
        intensity_->Layout(top[n++]);
        auto d = p.drop;
        auto files =
            DistributeRow({d.x + 10, d.y + 69, d.width - 20, 35}, {132, 83, 72}, {1, 0, 0}, 4);
        load_->Layout(files[0]);
        open_->Layout(files[1]);
        removeTrack_->Layout(files[2]);

        auto room = p.room;
        const auto bar = DistributeRow({room.x + 7, room.y + 7, room.width - 14, 29},
                                       {54, 50, 60, 48, 56, 48}, {1, 1, 1, 1, 1, 1}, 3);
        for (size_t i = 0; i < cameras_.size(); ++i) cameras_[i]->Layout(bar[i]);
        view_->Layout({room.x + 5, room.y + 42, room.width - 10, room.height - 72});
        hint_->Layout({room.x + 10, room.Bottom() - 27, room.width - 20, 23});

        auto c = p.controls;
        auto row = [&](float y, float h) { return Rect{c.x + 9, c.y + y, c.width - 18, h}; };
        clips_->Layout(row(8, 30));
        auto tabs = DistributeRow(row(44, 29), {100, 100}, {1, 1}, 4);
        xyzTab_->Layout(tabs[0]);
        orbitTab_->Layout(tabs[1]);
        float step = std::min(37.f, (c.height - 88) / 10);
        auto slot = [&](int i) { return row(80 + i * step, step - 3); };
        heading_->Layout(slot(0));
        for (int i = 0; i < 3; ++i) {
            auto cells = DistributeRow(slot(i + 1), {100, 100}, {0, 1}, 5);
            axisNames_[i]->Layout(cells[0]);
            axes_[i]->Layout(cells[1]);
        }
        coords_->Layout(slot(4));
        for (int i = 0; i < 2; ++i) {
            auto cells = DistributeRow(slot(5 + i), {70, 70, 70}, {1, 1, 1}, 4);
            for (int j = 0; j < 3; ++j) presets_[3 * i + j]->Layout(cells[j]);
        }
        stereo_->Layout(slot(7));
        auto buttons = DistributeRow(slot(8), {100, 90}, {1, 1}, 4);
        record_->Layout(buttons[0]);
        add_->Layout(buttons[1]);
        auto keyrow = DistributeRow(slot(9), {160, 76}, {1, 0}, 4);
        keys_->Layout(keyrow[0]);
        remove_->Layout(keyrow[1]);
        for (int i = 0; i < 8; ++i) {
            auto cells = DistributeRow(slot(i), {133, 85}, {0, 1}, 6);
            orbitLabels_[i]->Layout(cells[0]);
            orbitFields_[i]->Layout(cells[1]);
        }
        direction_->Layout(slot(8));
        apply_->Layout(slot(9));

        auto f = p.footer;
        auto transport = DistributeRow({f.x + 12, f.y + 8, f.width - 24, 29},
                                       {112, 150, 82, 73, 110, 76, 90, 78, 173, 142},
                                       {0, 1, 0, 0, 1, 0, 0, 0, 0, 0}, 5);
        motion_->Layout(transport[0]);
        seek_->Layout(transport[1]);
        render_->Layout(transport[2]);
        cancel_->Layout(transport[3]);
        progress_->Layout({transport[4].x, f.y + 18, transport[4].width, 9});
        format_->Layout(transport[5]);
        rate_->Layout(transport[6]);
        bits_->Layout(transport[7]);
        export_->Layout(transport[8]);
        save_->Layout(transport[9]);
        status_->Layout({f.x + 14, f.y + 43, f.width - 28, 26});
        warning_->Layout({f.x + 14, f.y + 71, f.width - 28, 26});
    }
};

constexpr auto css = R"CSS(
#studio-title { font-size: 15px; font-weight: 600; color: #5de0be; }
#load {background-color:#74ea59; color:#09190c; font-weight:650;}
#play {background-color:#47ddbd; color:#071c17; font-weight:600;}
#render {background-color:#f59a40; color:#291705; font-weight:600;}
#clock {color:#7af3c7; font-size:17px; font-weight:600;}
#status {color:#efc95e;}
)CSS";

int SelfTest(bool capture, bool drop = false) {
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
        tree.Layout({0, 0, 1440, 900}, theme.GetTokens());
        tree.Render(renderer, theme.GetTokens());
        if (!renderer.Pixels() || renderer.PixelWidth() != int(1440 * dpi / 96)) return 2;
    }
    if (drop) return panel->TestDrop(tree) ? 0 : 11;
    if (capture) {
        std::ofstream out("Surround3DStudio.bgra", std::ios::binary);
        out.write(reinterpret_cast<const char*>(renderer.Pixels()), 1440 * 900 * 4);
        if (!out) return 3;
    }
    panel->FocusForTest();
    tree.Render(renderer, theme.GetTokens());
    if (!panel->TestGesture(tree)) return 4;
    if (!panel->TestOrbit(tree)) return 5;
    if (capture) {
        tree.Layout({0, 0, 1440, 900}, theme.GetTokens());
        tree.Render(renderer, theme.GetTokens());
        std::ofstream out("Orbit.bgra", std::ios::binary);
        out.write(reinterpret_cast<const char*>(renderer.Pixels()), 1440 * 900 * 4);
    }
    tree.Layout({0, 0, 1100, 736}, theme.GetTokens());
    tree.Render(renderer, theme.GetTokens());
    return 0;
}
}  // namespace

int Run(std::wstring_view args) {
    if (args == L"--audio-test" || args == L"--check-pan") {
        try {
            if (args == L"--check-pan") return CheckPan("check.mp4", false) ? 0 : 9;
            return AudioTest(XER::Helper::Path::ToUtf8(std::filesystem::current_path()));
        } catch (const std::exception& error) {
            std::ofstream("studio-test.log") << error.what();
            return 10;
        }
    }
    if (args == L"--drop-test") return SelfTest(false, true);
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
        const int width = std::clamp(MulDiv(work.right - work.left, 96, dpi) - 24, 1100, 1440);
        const int height = std::clamp(MulDiv(work.bottom - work.top, 96, dpi) - 48, 736, 900);
        if (window.Create("XER  /  Surround 3D Studio", width, height)) {
            window.SetTheme(UI::Theme::Variant::Dark);
            window.SetSizeLimits(1100, 736, 0, 0);
            window.SetContent(panel);
            window.SetEventBus(panel->Events());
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
