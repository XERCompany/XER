#pragma once

#include "spatial_placement.h"
#include <memory>
#include <mutex>
#include <thread>

namespace XER::Surround {
using namespace XER::VideoEditor;

struct Orbit {
    double x = 0, y = 0, z = 0, radius = 3, height = 1, rpm = 6, duration = 10, smooth = 35;
    bool clockwise = true, active = false;
};

struct Source {
    std::string id, name;
    bool locked = false;
    double start = 0, duration = 10, rate = 1, offset = 0;
    SpatialPlacement placement;
    Orbit orbit;
    std::string path;
    std::shared_ptr<const std::vector<float>> audio;
    unsigned routes = 0;
    double Time(double cursor) const {
        return offset + rate * std::clamp(cursor - start, 0.0, duration);
    }
};

struct Scene {
    std::string session, ack, result, status;
    Json::UInt64 revision = 0;
    double cursor = 0;
    std::vector<Source> sources;
};

class Client {
   public:
    Client();
    bool Poll(Scene& scene);
    void Submit(const Scene& scene, const Source& source, const std::string& request);

   private:
    void Run(std::stop_token stop);
    std::mutex mutex_;
    std::string pending_;
    Scene latest_;
    bool updated_ = false;
    std::jthread worker_;
};

int Probe();
}  // namespace XER::Surround
