#include "xer_audio_file.h"

#include "audio/effects_rack/custom_effect.h"
#include "audio/effects_rack/custom_effect_algorithms.h"
#include "audio/effects_rack/custom_effect_core.h"
#include "audio/effects_rack/custom_effect_package.h"
#include "audio/fx_customs/fx_customs_presets.h"

#include "xer_jni_common.h"

namespace XER::Jni {
namespace {

Json ReportJson(const XER::Audio::FX::CustomEffectReport& report) {
    Json out = Json::MakeObject();
    out["label"] = report.label;
    out["nodeCount"] = static_cast<int64_t>(report.node_count);
    out["stageCount"] = static_cast<int64_t>(report.stage_count);
    out["channelCount"] = static_cast<int64_t>(report.channel_count);
    out["workerCount"] = static_cast<int64_t>(report.worker_count_used);
    out["peak"] = report.peak;
    out["rms"] = report.rms;
    out["text"] = XER::Audio::FX::BuildCustomEffectReportText(report);
    return out;
}

bool LoadInterleavedInput(const Json& in, AndroidAudio::AudioBuffer* audio, std::string* error) {
    return AndroidAudio::LoadAudioFile(StringAt(in, "inputPath"), audio, error);
}

Json RenderPackageFile(const XER::Audio::FX::CustomEffectPackage& package, const Json& in) {
    std::string error;
    AndroidAudio::AudioBuffer audio;
    if (!LoadInterleavedInput(in, &audio, &error)) return Failure(error);
    std::vector<float> output;
    XER::Audio::FX::CustomEffectReport report;
    if (!XER::Audio::FX::RunCustomEffectPackageInterleaved(
            package, static_cast<float>(audio.sample_rate), audio.samples,
            audio.channels, &output, &report, &error)) {
        return Failure(error);
    }
    audio.samples = std::move(output);
    if (!AndroidAudio::SaveAudioFile(StringAt(in, "outputPath"), audio, &error)) return Failure(error);
    Json result = ReportJson(report);
    result["frames"] = static_cast<int64_t>(audio.FrameCount());
    result["sampleRate"] = audio.sample_rate;
    return Success(result);
}

bool LoadPackageInput(const Json& in, XER::Audio::FX::CustomEffectPackage* package, std::string* error) {
    std::string text = StringAt(in, "package");
    if (text.empty()) {
        const std::string path = StringAt(in, "packagePath");
        if (path.empty()) {
            *error = "custom package requires package or packagePath";
            return false;
        }
        if (!ReadFileBytes(path, &text, error)) return false;
    }
    return XER::Audio::FX::DeserializeCustomEffectPackage(text, package, error);
}

}  // namespace

Json InvokeAudioFxCustom(const std::string& op, const Json& in) {
    if (op == "customPresets") {
        return Success(StringsToJson(XER::Audio::FX::Customs::ListFxCustomPresetNames()));
    }
    if (op == "customAlgorithms") {
        return Success(StringsToJson(XER::Audio::FX::ListCustomEffectAlgorithms()));
    }
    if (op == "renderCustomPreset") {
        std::string error;
        AndroidAudio::AudioBuffer audio;
        if (!LoadInterleavedInput(in, &audio, &error)) return Failure(error);
        std::vector<float> output;
        XER::Audio::FX::CustomEffectReport report;
        if (!XER::Audio::FX::Customs::RenderFxCustomPresetInterleaved(
                StringAt(in, "preset"), static_cast<float>(audio.sample_rate), audio.samples,
                audio.channels, &output, &report,
                StringAt(in, "plugin", "builtin://gain"), &error)) {
            return Failure(error);
        }
        audio.samples = std::move(output);
        if (!AndroidAudio::SaveAudioFile(StringAt(in, "outputPath"), audio, &error)) return Failure(error);
        Json result = ReportJson(report);
        result["frames"] = static_cast<int64_t>(audio.FrameCount());
        result["sampleRate"] = audio.sample_rate;
        return Success(result);
    }
    if (op == "validateCustomPackage") {
        XER::Audio::FX::CustomEffectPackage package;
        std::string error;
        if (!LoadPackageInput(in, &package, &error)) return Failure(error);
        if (!XER::Audio::FX::ValidateCustomEffectPackage(package, &error)) return Failure(error);
        Json result = Json::MakeObject();
        result["label"] = package.label;
        result["nodeCount"] = static_cast<int64_t>(package.nodes.size());
        return Success(result);
    }
    if (op == "renderCustomPackage") {
        XER::Audio::FX::CustomEffectPackage package;
        std::string error;
        if (!LoadPackageInput(in, &package, &error)) return Failure(error);
        return RenderPackageFile(package, in);
    }
    return Failure("unknown custom audio operation: " + op);
}

}  // namespace XER::Jni
