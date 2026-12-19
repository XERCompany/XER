#include "xer_audio_file.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "audio/midi_sequencing/midi_parser.h"
#include "audio/synth_engine/synth_env_adsr.h"
#include "audio/synth_engine/synth_osc_analog.h"

#include "xer_jni_common.h"

namespace XER::Jni {
namespace {

float MidiNoteFrequency(int note) {
    return static_cast<float>(440.0 * std::pow(2.0, (note - 69) / 12.0));
}

struct NoteSpec {
    int note = 69;
    double start = 0.0;
    double duration = 0.4;
    double velocity = 0.8;
};

void RenderNote(const NoteSpec& spec, int sample_rate, std::vector<float>* output) {
    const size_t start_frame = static_cast<size_t>(std::max(0.0, spec.start) * sample_rate);
    const size_t frames = static_cast<size_t>(std::max(0.02, spec.duration) * sample_rate);
    if (start_frame >= output->size()) return;
    const size_t count = std::min(frames, output->size() - start_frame);
    XER::Audio::Synth::SynthOscAnalog osc;
    XER::Audio::Synth::SynthEnvAdsr envelope;
    osc.SetWave(XER::Audio::Synth::SynthOscAnalog::Wave::SAW);
    osc.SetFrequency(MidiNoteFrequency(spec.note));
    envelope.Set(0.006f, 0.08f, 0.65f, std::min(0.18f, static_cast<float>(spec.duration) * 0.35f));
    envelope.NoteOn();
    const size_t release_at = static_cast<size_t>(count * 0.78);
    for (size_t i = 0; i < count; ++i) {
        if (i == release_at) envelope.NoteOff();
        (*output)[start_frame + i] += osc.Process(static_cast<float>(sample_rate))
            * envelope.Process(static_cast<float>(sample_rate))
            * static_cast<float>(spec.velocity) * 0.35f;
    }
}

}  // namespace

Json InvokeAudioMidi(const std::string& op, const Json& in) {
    if (op == "midiParse") {
        std::string error;
        std::vector<uint8_t> bytes;
        if (!AndroidAudio::ReadBinaryFile(StringAt(in, "path"), &bytes, &error)) return Failure(error);
        XER::Audio::MIDI::MidiParser parser;
        std::vector<XER::Audio::MIDI::MidiEvent> events;
        if (!parser.ParseStream(bytes.data(), bytes.size(), events)) {
            return Failure("XER MIDI parser rejected the stream (expected raw MIDI messages)");
        }
        Json list = Json::MakeArray();
        const size_t limit = static_cast<size_t>(NumberAt(in, "limit", 256.0));
        for (size_t i = 0; i < events.size() && i < limit; ++i) {
            const auto& event = events[i];
            Json item = Json::MakeObject();
            item["type"] = XER::Audio::MIDI::MidiParser::DescribeEventType(event.type);
            item["status"] = event.status;
            item["channel"] = event.channel;
            item["data1"] = event.data1;
            item["data2"] = event.data2;
            item["tick"] = static_cast<int64_t>(event.tick);
            list.Push(std::move(item));
        }
        Json result = Json::MakeObject();
        result["count"] = static_cast<int64_t>(events.size());
        result["events"] = list;
        return Success(result);
    }
    if (op == "midiRender") {
        std::vector<NoteSpec> notes;
        if (in.Has("notes") && in["notes"].IsArray()) {
            for (const Json& item : in["notes"].AsArray()) {
                if (!item.IsObject()) continue;
                NoteSpec note;
                note.note = static_cast<int>(item["note"].AsNumber(69));
                note.start = item["start"].AsNumber(0.0);
                note.duration = item["duration"].AsNumber(0.4);
                note.velocity = item["velocity"].AsNumber(0.8);
                notes.push_back(note);
            }
        }
        if (notes.empty()) {
            for (int i = 0; i < 8; ++i) {
                NoteSpec note;
                note.note = 60 + i * 2;
                note.start = i * 0.22;
                note.duration = 0.34;
                notes.push_back(note);
            }
        }
        double end = 0.0;
        for (const NoteSpec& note : notes) end = std::max(end, note.start + note.duration);
        end += 0.25;
        const int sample_rate = static_cast<int>(NumberAt(in, "sampleRate", 44100.0));
        std::vector<float> samples(static_cast<size_t>(end * sample_rate), 0.0f);
        for (const NoteSpec& note : notes) RenderNote(note, sample_rate, &samples);
        float peak = 0.0f;
        for (float sample : samples) peak = std::max(peak, std::fabs(sample));
        if (peak > 0.98f) {
            const float scale = 0.98f / peak;
            for (float& sample : samples) sample *= scale;
        }
        AndroidAudio::AudioBuffer audio;
        audio.samples = std::move(samples);
        audio.sample_rate = sample_rate;
        audio.channels = 1;
        audio.source_format = "midi";
        std::string error;
        if (!AndroidAudio::SaveAudioFile(StringAt(in, "outputPath"), audio, &error)) return Failure(error);
        Json result = Json::MakeObject();
        result["notes"] = static_cast<int64_t>(notes.size());
        result["duration"] = end;
        result["sampleRate"] = sample_rate;
        return Success(result);
    }
    return Failure("unknown midi audio operation: " + op);
}

}  // namespace XER::Jni
