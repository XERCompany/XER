#include "angle_renderer.h"
#include "video_utils.h"
#include "wrapper/angle/angle_engine_bridge.h"
#include "flux/core/logger.h"

namespace video {

static XER::Flux::Core::Logger& Log() {
    static XER::Flux::Core::Logger logger;
    return logger;
}

AngleRenderer::~AngleRenderer() { Shutdown(); }

bool AngleRenderer::Initialize(const std::string& /*device_hint*/) {
    bool angle_ok = XER::Bridge::Angle::IsAvailable();
    Log().Info("AngleRenderer",
               std::string("ANGLE: ") +
               (angle_ok ? "available" : "not available") +
               " | " + XER::Bridge::Angle::Summary());
    ready_ = angle_ok;
    return ready_;
}

void AngleRenderer::Shutdown() {
    if (ready_) {
        Log().Info("AngleRenderer", "Shutdown");
        ready_ = false;
    }
}

bool AngleRenderer::Render(const Frame& src, RenderTarget& target) {
    return utils::RenderCopyOrResize(ready_, src, target);
}

}  // namespace video