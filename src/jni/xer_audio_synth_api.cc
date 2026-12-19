#include "xer_audio_file.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "audio/synth_engine/synth_env_adsr.h"
#include "audio/synth_engine/synth_osc_analog.h"
#include "audio/synth_engine/synth_osc_fm.h"
#include "audio/synth_engine/synth_osc_noise.h"
#include "audio/synth_engine/synth_osc_wavetable.h"
#include "audio/synth_engine/synth_piano_commuted.h"
#include "audio/synth_engine/synth_string_ks.h"

#include "xer_jni_common.h"

namespace XER::Jni {
namespace {

float NoteFrequency(double note) {
    return static_cast<float>(440.0 * std::pow(2.0, (note - 69.0) / 12.0));
}

void Normalize(std::vector<float>* samples) {
    float peak = 0.0f;
    for (float sample : *samples) peak = std::max(peak, std::fabs(sample));
    if (peak > 0.98f) {
        const float scale = 0.98f / peak;
        for (float& sample : *samples) sample *= scale;
    }
}

bool RenderMono(const std::string& engine, int sample_rate, size_t frames,
                float frequency, int note, float velocity, const std::string& wave,
                std::vector<float>* output, std::string* error) {
    output->assign(frames, 0.0f);
    const size_t note_off_frame = static_cast<size_t>(frames * 0.78);
    if (engine == "analog" || engine == "wavetable" || engine == "fm" || engine == "noise") {
        XER::Audio::Synth::SynthEnvAdsr envelope;
        envelope.Set(0.008f, 0.12f, 0.72f, 0.24f);
        envelope.NoteOn();
        XER::Audio::Synth::SynthOscAnalog analog;
        XER::Audio::Synth::SynthOscFm fm;
        XER::Audio::Synth::SynthOscNoise noise;
        XER::Audio::Synth::SynthOscWavetable wavetable;
        analog.SetFrequency(frequency);
        if (wave == "square") analog.SetWave(XER::Audio::Synth::SynthOscAnalog::Wave::SQUARE);
        else if (wave == "triangle") analog.SetWave(XER::Audio::Synth::SynthOscAnalog::Wave::TRIANGLE);
        else analog.SetWave(XER::Audio::Synth::SynthOscAnalog::Wave::SAW);
        fm.SetCarrier(frequency);
        fm.SetModulator(std::max(1.0f, frequency * 0.5f));
        fm.SetIndex(2.2f);
        wavetable.SetFrequency(frequency);
        wavetable.SetSampleRate(static_cast<float>(sample_rate));
        for (size_t frame = 0; frame < frames; ++frame) {
            if (frame == note_off_frame) envelope.NoteOff();
            const float env = envelope.Process(static_cast<float>(sample_rate));
            float osc = 0.0f;
            if (engine == "analog") osc = analog.Process(static_cast<float>(sample_rate));
            else if (engine == "fm") osc = fm.Process(static_cast<float>(sample_rate));
            else if (engine == "noise") osc = noise.Process() * 0.45f;
            else osc = wavetable.Process(static_cast<float>(sample_rate));
            (*output)[frame] = osc * env * velocity;
        }
        return true;
    }

    if (engine == "string") {
        XER::Audio::Synth::StringKS string;
        if (!string.Initialize(static_cast<float>(sample_rate))) {
            *error = "string synth initialization failed";
            return false;
        }
        string.SetBrightness(0.82f);
        string.SetPluckPosition(0.18f);
        string.SetSustain(1.1f);
        string.NoteOn(frequency, velocity);
        return string.ProcessBlock(output->data(), frames);
    }
    if (engine == "piano") {
        XER::Audio::Synth::PianoCommuted piano;
        if (!piano.Initialize(static_cast<float>(sample_rate))) {
            *error = "piano synth initialization failed";
            return false;
        }
        piano.SetBoardSize(1.35f);
        piano.SetHammerHardness(0.58f);
        piano.NoteOn(note, velocity);
        return piano.ProcessBlock(output->data(), frames);
    }

    *error = "unknown synth engine: " + engine;
    return false;
}

}  // namespace

Json InvokeAudioSynth(const std::string& op, const Json& in) {
    if (op == "synthEngines") {
        return Success(StringsToJson({"analog", "wavetable", "fm", "noise", "string", "piano"}));
    }
    if (op == "synthRender") {
        std::string error;
        const std::string output_path = StringAt(in, "outputPath");
        if (output_path.empty()) return Failure("synthRender requires outputPath");
        const std::string engine = StringAt(in, "engine", "analog");
        const int sample_rate = static_cast<int>(NumberAt(in, "sampleRate", 44100.0));
        const double duration = std::max(0.01, NumberAt(in, "duration", 1.0));
        const int note = static_cast<int>(NumberAt(in, "note", 69.0));
        const float frequency = in.Has("frequency")
            ? static_cast<float>(NumberAt(in, "frequency", 440.0))
            : NoteFrequency(note);
        const float velocity = static_cast<float>(std::clamp(NumberAt(in, "velocity", 0.8), 0.0, 1.0));
        if (sample_rate < 8000 || sample_rate > 192000) return Failure("invalid synth sampleRate");
        const size_t frames = static_cast<size_t>(duration * sample_rate);
        std::vector<float> samples;
        if (!RenderMono(engine, sample_rate, frames, frequency, note, velocity,
                        StringAt(in, "wave", "saw"), &samples, &error)) {
            return Failure(error.empty() ? "synth render failed" : error);
        }
        Normalize(&samples);
        AndroidAudio::AudioBuffer audio;
        audio.samples = std::move(samples);
        audio.sample_rate = sample_rate;
        audio.channels = 1;
        audio.source_format = "synth";
        if (!AndroidAudio::SaveAudioFile(output_path, audio, &error)) return Failure(error);
        Json result = Json::MakeObject();
        result["engine"] = engine;
        result["frames"] = static_cast<int64_t>(frames);
        result["duration"] = duration;
        result["sampleRate"] = sample_rate;
        result["frequency"] = frequency;
        result["note"] = note;
        return Success(result);
    }
    return Failure("unknown synth audio operation: " + op);
}

}  // namespace XER::Jni
