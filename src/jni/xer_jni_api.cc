#include <jni.h>

#include <memory>
#include <string>

#include "xer_audio_analyzer.h"
#include "xer_audio_file.h"
#include "xer_audio_player.h"
#include "xer_fx_lab.h"
#include "xer_spatial_audio.h"
#include "xer_voice_transform.h"
#include "xer_player_shared.h"

namespace {

std::string ToStdString(JNIEnv* env, jstring value) {
    if (value == nullptr) return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    if (chars == nullptr) return {};
    const auto release = [env, value](const char* ptr) {
        env->ReleaseStringUTFChars(value, ptr);
    };
    std::unique_ptr<const char, decltype(release)> held(chars, release);
    return std::string(held.get());
}

jstring ToJString(JNIEnv* env, const std::string& value) {
    return env->NewStringUTF(value.c_str());
}

XER::AndroidAudio::XerAudioPlayer& Player() {
    return XER::AndroidAudio::SharedAudioPlayer();
}

}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_probe(JNIEnv* env, jclass, jstring path) {
    XER::AndroidAudio::AudioProbeReport report;
    std::string error;
    const std::string input = ToStdString(env, path);
    if (!XER::AndroidAudio::AnalyzeAudioFile(input, &report, &error)) {
        return ToJString(env, "ERROR: " + error);
    }
    return ToJString(env, XER::AndroidAudio::FormatProbeReport(input, report));
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_convert(JNIEnv* env, jclass, jstring input_path, jstring output_path) {
    std::string error;
    if (!XER::AndroidAudio::ConvertAudioFile(ToStdString(env, input_path), ToStdString(env, output_path), &error)) {
        return ToJString(env, error);
    }
    return ToJString(env, "");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_applyFx(JNIEnv* env, jclass, jstring input_path,
                                               jstring output_path, jstring chain_spec) {
    std::string error;
    if (!XER::AndroidAudio::ApplyEffectChainToFile(
            ToStdString(env, input_path), ToStdString(env, output_path), ToStdString(env, chain_spec), &error)) {
        return ToJString(env, error);
    }
    return ToJString(env, "");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_supportedEffects(JNIEnv* env, jclass) {
    std::string joined;
    for (const std::string& effect : XER::AndroidAudio::XerEffectChain::SupportedEffects()) {
        if (!joined.empty()) joined += ";";
        joined += effect;
    }
    return ToJString(env, joined);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerLoad(JNIEnv* env, jclass, jstring path) {
    std::string error;
    if (!Player().Load(ToStdString(env, path), &error)) {
        return ToJString(env, error);
    }
    return ToJString(env, "");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerStart(JNIEnv* env, jclass) {
    std::string error;
    if (!Player().Start(&error)) {
        return ToJString(env, error);
    }
    return ToJString(env, "");
}

extern "C" JNIEXPORT void JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerStop(JNIEnv*, jclass) {
    Player().Stop();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerIsPlaying(JNIEnv*, jclass) {
    return Player().IsPlaying() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerSeek(JNIEnv*, jclass, jdouble seconds) {
    return Player().Seek(seconds) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerReadState(JNIEnv* env, jobject, jdoubleArray out) {
    if (!out || env->GetArrayLength(out) < 3) return JNI_FALSE;
    // Read playing first. At EOF the native player publishes position before stopping.
    const bool playing = Player().IsPlaying();
    const jdouble values[] = {Player().PositionSeconds(), Player().DurationSeconds(),
                              playing ? 1.0 : 0.0};
    env->SetDoubleArrayRegion(out, 0, 3, values);
    return env->ExceptionCheck() ? JNI_FALSE : JNI_TRUE;
}

extern "C" JNIEXPORT jdouble JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerGetPosition(JNIEnv*, jclass) {
    return Player().PositionSeconds();
}

extern "C" JNIEXPORT jdouble JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerGetDuration(JNIEnv*, jclass) {
    return Player().DurationSeconds();
}

extern "C" JNIEXPORT void JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerSetVolume(JNIEnv*, jclass, jfloat volume) {
    Player().SetVolume(volume);
}

extern "C" JNIEXPORT void JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerSetLooping(JNIEnv*, jclass, jboolean looping) {
    Player().SetLooping(looping == JNI_TRUE);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerPause(JNIEnv*, jclass) {
    return Player().Pause() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerResume(JNIEnv* env, jclass) {
    std::string error;
    const bool ok = Player().Resume(&error);
    return ToJString(env, ok ? "" : error);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerIsLoaded(JNIEnv*, jclass) {
    return Player().IsLoaded() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerDescribe(JNIEnv* env, jclass) {
    return ToJString(env, Player().Describe());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerSetEffectEnabled(
        JNIEnv* env, jclass, jstring effect, jboolean enabled) {
    return Player().SetEffectEnabled(ToStdString(env, effect), enabled == JNI_TRUE) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_xer_native_sdk_XerAudioNative_playerSetEffectParameter(
        JNIEnv* env, jclass, jstring effect, jstring parameter, jfloat value) {
    return Player().SetEffectParameter(ToStdString(env, effect), ToStdString(env, parameter), value)
        ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_spatialRender(
        JNIEnv* env, jclass, jstring input_path, jstring output_path,
        jfloat azimuth, jfloat elevation, jfloat distance, jstring mode) {
    std::string error;
    if (!XER::AndroidAudio::ApplySpatialPanoramaToFile(
            ToStdString(env, input_path), ToStdString(env, output_path),
            azimuth, elevation, distance, ToStdString(env, mode), &error)) {
        return ToJString(env, error);
    }
    return ToJString(env, "");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_supportedSpatialModes(JNIEnv* env, jclass) {
    return ToJString(env, XER::AndroidAudio::SupportedSpatialModes());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_voiceTransform(
        JNIEnv* env, jclass, jstring input_path, jstring output_path, jstring preset) {
    std::string error;
    if (!XER::AndroidAudio::ApplyVoiceTransformToFile(
            ToStdString(env, input_path), ToStdString(env, output_path), ToStdString(env, preset), &error)) {
        return ToJString(env, error);
    }
    return ToJString(env, "");
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_xer_native_sdk_XerAudioNative_supportedVoicePresets(JNIEnv* env, jclass) {
    return ToJString(env, XER::AndroidAudio::SupportedVoicePresets());
}
