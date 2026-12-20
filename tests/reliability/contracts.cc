#include "content/ai/sd_base/sd_nn_ops.h"
#include "app/app_audio_processor.h"
#include "cache/cache_configuration.h"
#include "crash/crash_report.h"
#include "gpu_video/cuda_decode.h"
#include "javascript/common/task_payload.h"
#include "jni/xer_audio_types.h"
#include "lsui/lsui.h"
#include "native/plugin/pxer/pxer_global_hooks.h"
#include "network/net_client.h"
#include "security_flash/security_flash.h"
#include "v8/v8_initializer.h"
#include "wrapper/ffmpeg/ffmpeg_engine_bridge.h"
#include "xer/xer_buffer.h"
#include "check.h"
#include <csignal>
#include <type_traits>

int main() {
    using namespace XER;
    // Check entry points without starting a VM, a window or a plug-in.
    static_assert(std::is_same_v<decltype(&Lsui::RunScript), int (*)(lua_State*, const char*)>);
    static_assert(std::is_same_v<decltype(&V8Runtime::EnsureInitialized), void (*)(int)>);
    static_assert(std::is_same_v<decltype(&pxer_hooks::CallAll), void (*)(const std::string&, void*)>);
    static_assert(std::is_same_v<decltype(Xer::XerBuffer::FromFile(".")), Xer::XerBuffer>);
    static_assert(std::is_same_v<decltype(Network::Get("")), Network::NetResponse>);
    CHECK(!Network::NetResponse{}.ok && !Cache::CacheConfiguration{}.clean);
    CHECK(!SecurityFlash::DriveInfo{}.ready);
    CHECK(JavaScript::Common::TaskPayload{}.sequence == 0);

    using namespace AI::SDBase;
    Blob values{1, 2};
    nn::GroupNorm(values, 2, 1, 1, nullptr, nullptr, 0);
    CHECK(values == Blob{1, 2});
    CHECK(nn::CatChannels(values, values, 0, 1).empty());
    CHECK(nn::CatChannels(values, values, 1, 2) == Blob{1, 2, 1, 2});
    CHECK(nn::LinearSpatial(values, 2, 1, 1, nullptr, nullptr).empty());
    SdWeightTensor weights;
    weights.shape = {1, 2};
    weights.data = {2, 3};
    CHECK(nn::LinearSpatial(values, 2, 1, 1, &weights, nullptr) == Blob{8});
    CHECK(nn::Upsample2x(values, 1, 1, 2) == Blob{1, 1, 2, 2, 1, 1, 2, 2});
    CHECK(nn::Upsample2x(values, 1, INT_MAX, 1).empty());

    AndroidAudio::AudioBuffer input;
    input.samples = {1, 2, 3};
    input.channels = 2;
    CHECK(input.FrameCount() == 1);
    input.channels = 0;
    CHECK(input.FrameCount() == 0);
    App::AudioProcessor processor;
    CHECK(!processor.ApplyPreset("clean") && processor.Initialize());
    CHECK(!processor.ApplyPreset("unknown") && processor.ApplyPreset("clean"));
    CHECK(!processor.ApplyEffectLive("") && processor.ApplyEffectLive("eq"));

    GpuVideo::CudaDecodeProbe probe;
    probe.ffmpeg_hwaccel_cuda = true;
    CHECK(!probe.Available());
    probe.cuda_device = true;
    CHECK(probe.Available());
    CHECK(Bridge::FFmpeg::VideoFrameInfo{}.data.empty());

    CrashReport report;
    report.signal_num = SIGILL;
    report.signal_name = CrashReport::SignalName(SIGILL);
    report.script_path = "example.js";
    const auto text = report.FormatText();
    CHECK(text.find("SIGILL") != std::string::npos && text.find("example.js") != std::string::npos);
}
