#pragma once
#include "studio_client.h"
#include <atomic>
#include <array>
#include <functional>

namespace XER::Surround {
constexpr int kRate = 48000, kChannels = 16;
using Samples = std::vector<float>;
using Buffer = std::shared_ptr<const Samples>;

struct Levels {
    std::array<float, kChannels> peaks{};
    float left = 0, right = 0, rms = 0;
};

struct Session {
    Scene scene;
    double intensity = 85, volume = 80;
    size_t Frames() const;
};

struct Job {
    std::atomic_bool cancel{false};
    std::atomic<double> fraction{0};
    std::mutex mutex;
    Levels levels;
};

struct Output {
    int rate = 48000, bits = 24;
    bool flac = false;
};

void ApplyOrbit(Source& source);
void Import(Session& session, const std::string& path, Job& job);
void Save(const Session& session, const std::string& path);
Session Open(const std::string& path, Job& job);
Buffer RenderAudio(const Session& session, Job& job);
void Export(Buffer mix, const std::string& path, Output format, Job& job);

class Preview {
    struct State;
    std::unique_ptr<State> state_;

   public:
    Preview();
    ~Preview();
    void Start(const Session& session, double time, Buffer mix = {});
    void Stop();
    bool Update(double& time, Levels& levels);
};
bool CheckPan(const std::string& path, bool clockwise);
int AudioTest(const std::string& directory);
}  // namespace XER::Surround
