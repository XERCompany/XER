#include "xer_audio_analyzer.h"
#include "xer_audio_file.h"
#include "xer_audio_player.h"
#include "xer_effect_chain.h"
#include "xer_fx_lab.h"
#include "xer_player_shared.h"
#include "xer_spatial_audio.h"
#include "xer_voice_transform.h"

#include "xer_jni_common.h"
#include "xer_jni_modules.h"

namespace XER::Jni {

Json InvokeAudio(const std::string& op, const Json& in) {
    using namespace XER::AndroidAudio;
    std::string error;
    if (op == "probe") {
        AudioProbeReport report;
        const std::string path = StringAt(in, "path");
        if (!AnalyzeAudioFile(path, &report, &error)) return Failure(error);
        return Success(FormatProbeReport(path, report));
    }
    if (op == "convert") {
        if (!ConvertAudioFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "applyFx") {
        if (!ApplyEffectChainToFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"), StringAt(in, "chainSpec"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "supportedEffects") return Success(StringsToJson(XerEffectChain::SupportedEffects()));
    if (op == "spatialRender") {
        if (!ApplySpatialPanoramaToFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"),
                                        static_cast<float>(NumberAt(in, "azimuth")),
                                        static_cast<float>(NumberAt(in, "elevation")),
                                        static_cast<float>(NumberAt(in, "distance", 1.0)),
                                        StringAt(in, "mode"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "voiceTransform") {
        if (!ApplyVoiceTransformToFile(StringAt(in, "inputPath"), StringAt(in, "outputPath"), StringAt(in, "preset"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerLoad") {
        if (!SharedAudioPlayer().Load(StringAt(in, "path"), &error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerStart") {
        if (!SharedAudioPlayer().Start(&error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerResume") {
        if (!SharedAudioPlayer().Resume(&error)) return Failure(error);
        return Success(true);
    }
    if (op == "playerStop") {
        SharedAudioPlayer().Stop();
        return Success(true);
    }
    if (op == "playerPause") return Success(SharedAudioPlayer().Pause());
    if (op == "playerSeek") return Success(SharedAudioPlayer().Seek(NumberAt(in, "seconds")));
    if (op == "playerIsPlaying") return Success(SharedAudioPlayer().IsPlaying());
    if (op == "playerIsLoaded") return Success(SharedAudioPlayer().IsLoaded());
    if (op == "playerPosition") return Success(SharedAudioPlayer().PositionSeconds());
    if (op == "playerDuration") return Success(SharedAudioPlayer().DurationSeconds());
    if (op == "playerDescribe") return Success(SharedAudioPlayer().Describe());
    if (op == "playerSetVolume") {
        SharedAudioPlayer().SetVolume(static_cast<float>(NumberAt(in, "volume", 1.0)));
        return Success(true);
    }
    if (op == "playerSetLooping") {
        SharedAudioPlayer().SetLooping(BoolAt(in, "looping"));
        return Success(true);
    }
    if (op == "playerSetEffectEnabled") {
        return Success(SharedAudioPlayer().SetEffectEnabled(StringAt(in, "effect"), BoolAt(in, "enabled", true)));
    }
    if (op == "playerSetEffectParameter") {
        return Success(SharedAudioPlayer().SetEffectParameter(StringAt(in, "effect"), StringAt(in, "parameter"), static_cast<float>(NumberAt(in, "value"))));
    }
    if (op == "customPresets" || op == "customAlgorithms" || op == "renderCustomPreset"
        || op == "validateCustomPackage" || op == "renderCustomPackage") {
        return InvokeAudioFxCustom(op, in);
    }
    if (op == "synthEngines" || op == "synthRender") return InvokeAudioSynth(op, in);
    if (op == "midiParse" || op == "midiRender") return InvokeAudioMidi(op, in);
    return Failure("unknown audio operation: " + op);
}

}  // namespace XER::Jni
