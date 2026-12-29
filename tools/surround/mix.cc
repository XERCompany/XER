#include <windows.h>
#include "content/video/wasapi_render_client.h"
#include "wrapper/ffmpeg/ffmpeg_stereo_io.h"
#include "mix.h"
#include "audio/spatial_panorama/spatial_binaural_panner.h"
#include "helper/path_utils.h"
#include <filesystem>
#include <fstream>
#include <numbers>
#include <format>
#include <stdexcept>

namespace XER::Surround {
namespace fs = std::filesystem;
namespace Path = XER::Helper::Path;
namespace {
constexpr size_t kBlock = 256;
constexpr size_t kMaxFrames = size_t(kRate) * 60 * 30;
constexpr double pi = std::numbers::pi;
using Error = std::runtime_error;

struct Scratch {
    fs::path file;
    explicit Scratch(const fs::path& folder = fs::temp_directory_path()) {
        wchar_t name[MAX_PATH]{};
        if (!GetTempFileNameW(folder.c_str(), L"x3d", 0, name))
            throw Error("Не удалось создать временный файл");
        file = name;
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove(file, ec);
    }
    void Publish(const fs::path& destination) {
        if (!MoveFileExW(file.c_str(), destination.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw Error("Не удалось сохранить файл. Проверьте путь и права доступа.");
    }
};

void Check(Job& job) {
    if (job.cancel) throw Error("Операция отменена");
}

class Mixer {
    const Session& session_;
    std::array<Audio::Spatial::BinauralPanner, kChannels> panners_;
    float left_[kBlock], right_[kBlock], mono_[kBlock];

   public:
    explicit Mixer(const Session& s) : session_(s) {
        for (size_t i = 0; i < s.scene.sources.size(); ++i)
            if (!panners_[i].Prepare(kRate, kBlock)) throw Error("Ошибка подготовки HRTF");
    }

    void Mix(size_t frame, size_t count, float* output, Levels& levels) {
        const auto& sources = session_.scene.sources;
        std::fill_n(output, count * 2, 0.f);
        float blend = float(session_.intensity * .01);
        for (size_t node = 0; node < sources.size(); ++node) {
            const auto& placement = sources[node].placement;
            std::array<float, 2 * kBlock> dry{};
            bool used = false;
            for (size_t track = 0; track < sources.size(); ++track) {
                const auto& input = sources[track];
                if (!(input.routes & (1u << node)) || !input.audio) continue;
                used = true;
                const auto& samples = *input.audio;
                for (size_t i = 0; i < count && frame + i < samples.size() / 2; ++i) {
                    for (size_t channel = 0; channel < 2; ++channel) {
                        float value = samples[2 * (frame + i) + channel];
                        dry[2 * i + channel] += value;
                        levels.peaks[track] = std::max(levels.peaks[track], std::abs(value));
                    }
                }
            }
            if (!used) continue;
            float wet = placement.enabled ? blend : 0;
            if (wet > 0) {
                auto p = PositionAt(placement, double(frame) / kRate);
                double h = std::hypot(p.x, p.y);
                auto& pan = panners_[node];
                pan.SetCoordinate({float(std::atan2(p.x, p.y) * 180 / pi),
                                   float(std::atan2(p.z, h) * 180 / pi),
                                   float(std::max(.15, std::hypot(h, p.z)))});
                for (size_t i = 0; i < count; ++i)
                    mono_[i] = .5f * (dry[2 * i] + dry[2 * i + 1]);
                if (!pan.ProcessBlock(mono_, count, left_, right_))
                    throw Error("Ошибка пространственного микшера");
            }
            for (size_t i = 0; i < count; ++i) {
                output[2 * i] += wet ? std::lerp(dry[2 * i], left_[i], wet) : dry[2 * i];
                output[2 * i + 1] +=
                    wet ? std::lerp(dry[2 * i + 1], right_[i], wet) : dry[2 * i + 1];
            }
        }
        double squares = 0;
        for (size_t i = 0; i < count * 2; ++i) {
            auto& sample = output[i];
            sample = std::clamp(sample * float(session_.volume * .01), -1.f, 1.f);
            auto& peak = i % 2 ? levels.right : levels.left;
            peak = std::max(peak, std::abs(sample));
            squares += sample * sample;
        }
        levels.rms = std::max(levels.rms, float(std::sqrt(squares / (2 * count))));
    }
};
}  // namespace

size_t Session::Frames() const {
    size_t frames = 0;
    for (const auto& s : scene.sources)
        if (s.audio) frames = std::max(frames, s.audio->size() / 2);
    return frames;
}

void ApplyOrbit(Source& source) {
    auto& orbit = source.orbit;
    double turns = orbit.rpm * orbit.duration / 60;
    const int steps = std::clamp(int(std::ceil(turns * 64)), 32, 1023);
    if (turns > 60 || std::abs(orbit.x) + orbit.radius > 50 ||
        std::abs(orbit.y) + orbit.radius > 50 || std::abs(orbit.z + orbit.height) > 50)
        throw Error("Орбита выходит за ±50 м или превышает 60 оборотов");
    auto& placement = source.placement;
    placement.enabled = orbit.active = true;
    placement.keys.clear();
    for (int i = 0; i <= steps; ++i) {
        double t = double(i) / steps;
        double eased = std::lerp(t, t * t * (3 - 2 * t), orbit.smooth * .01);
        double a = (orbit.clockwise ? 1 : -1) * 2 * pi * turns * eased;
        placement.keys.push_back(
            {source.Time(source.start) + orbit.duration * t * source.rate,
             {orbit.x + orbit.radius * std::sin(a), orbit.y + orbit.radius * std::cos(a),
              orbit.z + orbit.height}});
    }
    placement.position = placement.keys.front().position;
}

void Import(Session& session, const std::string& path, Job& job) {
    auto& sources = session.scene.sources;
    if (sources.size() >= kChannels) throw Error("Доступно 16 входов");
    const auto file = fs::absolute(Path::FromUtf8(path));
    if (!fs::is_regular_file(file)) throw Error("Аудиофайл не найден");
    size_t budget = size_t(2) * 1024 * 1024 * 1024;
    for (const auto& input : sources)
        if (input.audio) budget -= input.audio->size() * sizeof(float);
    const size_t limit = std::min(kMaxFrames, budget / (2 * sizeof(float)));
    auto samples = std::make_shared<Samples>(
        Bridge::FFmpeg::ReadStereo(Path::ToUtf8(file), kRate, limit, job.cancel));
    if (samples->empty()) throw Error("Пустой аудиофайл");
    for (auto& v : *samples)
        if (!std::isfinite(v)) v = 0;
    Source s;
    s.path = Path::ToUtf8(file);
    s.name = Path::ToUtf8(file.filename());
    s.id = std::to_string(sources.size() + 1);
    s.routes = 1u << sources.size();
    s.duration = double(samples->size() / 2) / kRate;
    s.orbit.duration = std::min(s.duration, 10.);
    s.audio = samples;
    s.placement.enabled = true;
    double angle = sources.size() * 2.4;
    s.placement.position = {2 * std::sin(angle), 2 * std::cos(angle), 0};
    sources.push_back(std::move(s));
}

Buffer RenderAudio(const Session& session, Job& job) {
    Check(job);
    auto frames = session.Frames();
    if (!frames) throw Error("Загрузите аудио для рендера");
    auto out = std::make_shared<Samples>(frames * 2);
    Mixer mixer(session);
    Levels levels;
    for (size_t i = 0; i < frames; i += kBlock) {
        Check(job);
        size_t count = std::min(kBlock, frames - i);
        mixer.Mix(i, count, out->data() + 2 * i, levels);
        if (i % (16 * kBlock) == 0 || i + count == frames) {
            std::lock_guard lock(job.mutex);
            job.levels = levels;
            levels = {};
            job.fraction = double(i + count) / frames;
        }
    }
    return out;
}

void Export(Buffer mix, const std::string& path, Output format, Job& job) {
    const auto destination = fs::absolute(Path::FromUtf8(path));
    Scratch encoded(destination.parent_path());
    // The muxer derives its container from the suffix. Keep staging on
    // the destination volume so publishing remains one atomic rename.
    auto staged = encoded.file;
    staged += format.flac ? ".flac" : ".wav";
    fs::rename(encoded.file, staged);
    encoded.file = staged;
    Bridge::FFmpeg::WriteStereo(Path::ToUtf8(staged), *mix, kRate, format.rate, format.bits,
                                format.flac, job.cancel);
    Check(job);
    encoded.Publish(destination);
}

void Save(const Session& session, const std::string& path) {
    Json::Value root;
    root["version"] = 1;
    root["intensity"] = session.intensity;
    root["volume"] = session.volume;
    root["inputs"] = Json::arrayValue;
    for (const auto& s : session.scene.sources) {
        Json::Value row;
        row["file"] = s.path;
        row["routes"] = s.routes;
        row["placement"] = SpatialJson(s.placement);
        const auto& o = s.orbit;
        for (double value : {o.x, o.y, o.z, o.radius, o.height, o.rpm, o.duration, o.smooth})
            row["orbit"].append(value);
        row["clockwise"] = o.clockwise;
        row["active"] = o.active;
        root["inputs"].append(row);
    }
    auto file = fs::absolute(Path::FromUtf8(path));
    Scratch temp(file.parent_path());
    std::ofstream stream(temp.file);
    stream << root;
    stream.close();
    if (!stream) throw Error("Ошибка записи проекта");
    temp.Publish(file);
}

Session Open(const std::string& path, Job& job) {
    auto file = Path::FromUtf8(path);
    if (fs::file_size(file) > 16 * 1024 * 1024) throw Error("Слишком большой проект");
    std::ifstream input(file);
    Json::Value root;
    input >> root;
    const auto& rows = root["inputs"];
    if (root["version"] != 1 || !rows.isArray() || rows.size() > kChannels)
        throw Error("Неверный проект");
    Session result;
    result.intensity = std::clamp(root["intensity"].asDouble(), 0., 100.);
    result.volume = std::clamp(root["volume"].asDouble(), 0., 100.);
    for (auto& row : rows) {
        const auto& params = row["orbit"];
        if (!params.isArray() || params.size() != 8) throw Error("Ошибка параметров орбиты");
        auto source = Path::FromUtf8(row["file"].asString());
        if (!source.is_absolute() || source.wstring().starts_with(L"\\\\"))
            throw Error("Требуется локальный путь к аудиофайлу");
        Import(result, Path::ToUtf8(source), job);
        auto& s = result.scene.sources.back();
        s.routes = row["routes"].asUInt() & ((1u << rows.size()) - 1);
        if (!ReadSpatial(row["placement"], s.placement)) throw Error("Неверная траектория");
        auto& o = s.orbit;
        int n = 0;
        for (auto p :
             {&o.x, &o.y, &o.z, &o.radius, &o.height, &o.rpm, &o.duration, &o.smooth}) {
            *p = params[n++].asDouble();
            if (!std::isfinite(*p) || std::abs(*p) > 1800)
                throw Error("Неверные параметры орбиты");
        }
        o.clockwise = row["clockwise"].asBool();
        o.active = row["active"].asBool();
    }
    return result;
}

// Use the same shared-mode endpoint as VideoEditor. Padding is in source
// frames, so the cursor follows consumed samples instead of UI timer ticks.
struct Preview::State {
    Content::Video::WasapiRenderClient device;
    Session session;
    Mixer mixer;
    Buffer rendered;
    Samples scratch;
    size_t next = 0, total = 0;
    bool started = false;

    State(const Session& project, double time, Buffer mix)
        : session(project), mixer(session), rendered(std::move(mix)) {
        total = session.Frames();
        next = std::min(total, size_t(time * kRate));
        WAVEFORMATEX format{WAVE_FORMAT_IEEE_FLOAT, 2, kRate, kRate * 8, 8, 32, 0};
        constexpr DWORD flags =
            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (!device.OpenDevice() || !device.Initialize(format, flags, 1200000, nullptr))
            throw Error("WASAPI: " + device.LastError());
        scratch.resize(2 * device.buffer_frames());
    }

    bool Fill(double& time, Levels& levels) {
        UINT32 padding = 0;
        if (FAILED(device.client()->GetCurrentPadding(&padding)))
            throw Error("Устройство отключено");
        time = double(next - std::min<size_t>(next, padding)) / kRate;
        if (next == total) return padding > 0;
        auto frames = std::min<size_t>(total - next, device.buffer_frames() - padding);
        if (!frames) return true;
        levels = {};
        for (size_t i = 0; i < frames; i += kBlock) {
            auto count = std::min(kBlock, frames - i);
            mixer.Mix(next + i, count, scratch.data() + 2 * i, levels);
        }
        BYTE* target = nullptr;
        auto* client = device.render_client();
        if (FAILED(client->GetBuffer(UINT32(frames), &target)))
            throw Error("Ошибка буфера WASAPI");
        const float* pcm = rendered ? rendered->data() + next * 2 : scratch.data();
        std::memcpy(target, pcm, frames * 2 * sizeof(float));
        if (FAILED(client->ReleaseBuffer(UINT32(frames), 0)))
            throw Error("Ошибка вывода WASAPI");
        next += frames;
        if (!started && !device.Start()) throw Error(device.LastError());
        started = true;
        return true;
    }
};

Preview::Preview() = default;
Preview::~Preview() = default;
void Preview::Start(const Session& project, double time, Buffer mix) {
    state_ = std::make_unique<State>(project, time, mix);
}
void Preview::Stop() {
    state_.reset();
}
bool Preview::Update(double& time, Levels& levels) {
    return state_ && state_->Fill(time, levels);
}

bool CheckPan(const std::string& path, bool clockwise) {
    std::atomic_bool cancel{false};
    auto samples = Bridge::FFmpeg::ReadStereo(path, kRate, kRate * 3, cancel);
    if (samples.size() < size_t(kRate) * 3.6) return false;
    auto louder = [&](double t, bool right) {
        double energy[2] = {};
        for (size_t i = size_t(t * kRate); i < size_t((t + .15) * kRate); ++i) {
            for (int ch = 0; ch < 2; ++ch) {
                double sample = samples[2 * i + ch];
                energy[ch] += sample * sample;
            }
        }
        return energy[right] > energy[!right] * 1.2;
    };
    return louder(.4, clockwise) && louder(1.4, !clockwise);
}

int AudioTest(const std::string& directory) {
    const auto folder = Path::FromUtf8(directory);
    auto file = [&](const char* name) { return Path::ToUtf8(folder / name); };
    Job job;
    Session session;
    Import(session, file("input.wav"), job);
    auto& s = session.scene.sources.front();
    s.orbit.rpm = 30;
    s.orbit.duration = 2;
    s.orbit.smooth = 0;
    ApplyOrbit(s);
    session.intensity = 100;
    Save(session, file("orbit.xerspace"));
    auto restored = Open(file("orbit.xerspace"), job);
    auto mix = RenderAudio(restored, job);
    if (job.fraction != 1 || !restored.scene.sources[0].orbit.active) return 5;
    Export(mix, file("orbit.wav"), {44100, 16, false}, job);
    Export(mix, file("orbit.flac"), {48000, 24, true}, job);
    if (!CheckPan(file("orbit.wav"), true) || !CheckPan(file("orbit.flac"), true)) return 8;
    restored.scene.sources[0].routes = 0;
    auto muted = RenderAudio(restored, job);
    for (auto sample : *muted)
        if (sample != 0) return 6;
    job.cancel = true;
    try {
        RenderAudio(session, job);
    } catch (const Error&) {
        return 0;
    }
    return 7;
}
}  // namespace XER::Surround
