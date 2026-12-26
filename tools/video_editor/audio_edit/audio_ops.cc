#include "audio_edit/audio_ops.h"

#include <cctype>
#include <cmath>
#include <utility>

#include "plugin_host.h"

namespace XER::VideoEditor::AudioEdit {
namespace {

using Params = std::vector<float>;
using Ctx = AudioOpContext;

bool SilenceError(std::string* error) {
    if (error != nullptr) *error = "the selection is silent";
    return false;
}

// "threshold_db" -> {"Threshold", "dB"}; "1k_hz" -> {"1k", "Hz"}.
AudioOpParam FromRegistry(const XER_ParamDesc& p) {
    AudioOpParam out;
    out.id = p.name;
    out.min = p.min_value;
    out.max = p.max_value;
    out.value = p.default_value;
    std::string label = p.name;
    static constexpr std::pair<const char*, const char*> kUnits[] = {
        {"_db", "dB"}, {"_ms", "ms"}, {"_hz", "Hz"}, {"_s", "s"}};
    for (const auto& [suffix, unit] : kUnits) {
        const std::string s = suffix;
        if (label.size() > s.size() && label.ends_with(s)) {
            label.resize(label.size() - s.size());
            out.unit = unit;
            break;
        }
    }
    for (char& c : label) {
        if (c == '_') c = ' ';
    }
    if (!label.empty()) {
        label[0] = static_cast<char>(
            std::toupper(static_cast<unsigned char>(label[0])));
    }
    out.label = std::move(label);
    if (out.id == "root" && out.max == 11.0f) {
        out.options = {"C", "C#", "D", "D#", "E", "F",
                       "F#", "G", "G#", "A", "A#", "B"};
    } else if (out.id == "scale" && out.max == 3.0f) {
        out.options = {"Chromatic", "Major", "Natural minor",
                       "Harmonic minor"};
    }
    return out;
}

const std::vector<std::string> kFadeShapes = {"Linear", "Equal power",
                                              "S-curve", "Exponential"};

AudioOp FadeOp(const char* id, const char* label, bool fade_in) {
    return {id, label, "Level", "Fades the selection along a curve.",
            {{"shape", "Shape", 0, 3, 1, "", kFadeShapes}},
            [fade_in](Pcm& p, const Params& v, const Ctx&, std::string*) {
                Fade(p, fade_in,
                     static_cast<FadeShape>(static_cast<int>(v[0])));
                return true;
            }};
}

AudioOp Simple(const char* id, const char* label, const char* group,
               const char* help, void (*fn)(Pcm&)) {
    return {id, label, group, help, {},
            [fn](Pcm& p, const Params&, const Ctx&, std::string*) {
                fn(p);
                return true;
            }};
}

std::vector<AudioOp> BuildOps() {
    std::vector<AudioOp> ops = {
        {"gain", "Gain", "Level", "Raises or lowers the level.",
         {{"db", "Gain", -60, 36, 3, "dB", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string*) {
             Gain(p, v[0]);
             return true;
         }},
        {"normalize_peak", "Normalize peak", "Level",
         "Scales so the loudest sample lands on the target.",
         {{"target", "Target", -30, 0, -1, "dB", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string* e) {
             return NormalizePeak(p, v[0]) || SilenceError(e);
         }},
        {"normalize_lufs", "Match loudness", "Level",
         "EBU R128: -14 streaming, -16 podcasts, -23 broadcast. The gain "
         "stops at the true-peak ceiling.",
         {{"target", "Target", -36, -6, -16, "LUFS", {}},
          {"ceiling", "Ceiling", -9, 0, -1, "dBTP", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string* e) {
             return NormalizeLoudness(p, v[0], v[1]) || SilenceError(e);
         }},
        FadeOp("fade_in", "Fade in", true),
        FadeOp("fade_out", "Fade out", false),
        Simple("remove_dc", "Remove DC offset", "Level",
               "Centers the waveform on zero.", &RemoveDc),
        {"stretch", "Change duration", "Time & pitch",
         "Stretches time at the same pitch; 100 % keeps the length.",
         {{"percent", "Duration", 25, 400, 150, "%", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string* e) {
             return TimeStretch(p, v[0] / 100.0, e);
         }},
        {"pitch", "Change pitch", "Time & pitch",
         "Shifts pitch and keeps the duration.",
         {{"semitones", "Semitones", -24, 24, 2, "st", {}},
          {"cents", "Fine", -100, 100, 0, "ct", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string* e) {
             return PitchShift(p, v[0] + v[1] / 100.0, e);
         }},
        Simple("reverse", "Reverse", "Time & pitch",
               "Plays the selection backwards.", &Reverse),
        {"denoise", "Noise reduction", "Restoration",
         "Select noise only, press Learn noise, then select what to "
         "clean.",
         {{"amount", "Amount", 0, 100, 85, "%", {}},
          {"reduction", "Reduction", 3, 48, 18, "dB", {}}},
         [](Pcm& p, const Params& v, const Ctx& c, std::string* e) {
             static const NoiseProfile kNone;
             return ReduceNoise(p, c.noise != nullptr ? *c.noise : kNone,
                                v[0] / 100.0, v[1], e);
         }},
        {"declick", "Click removal", "Restoration",
         "Repairs clicks and vinyl pops.",
         {{"sensitivity", "Sensitivity", 0, 100, 50, "%", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string*) {
             RemoveClicks(p, v[0] / 100.0);
             return true;
         }},
        {"truncate_silence", "Shorten silence", "Restoration",
         "Cuts long pauses down to a fixed length.",
         {{"threshold", "Threshold", -80, -20, -45, "dB", {}},
          {"minimum", "Pauses over", 0.1f, 5, 0.6f, "s", {}},
          {"keep", "Shorten to", 0, 2, 0.25f, "s", {}}},
         [](Pcm& p, const Params& v, const Ctx&, std::string*) {
             TruncateSilence(p, v[0], v[1], v[2]);
             return true;
         }},
        Simple("invert", "Invert phase", "Channels", "Flips the polarity.",
               &InvertPhase),
        Simple("swap", "Swap channels", "Channels",
               "Exchanges left and right.", &SwapChannels),
    };
    for (const PluginDesc* desc :
         SharedPluginHost().OfKind(XER_PLUGIN_AUDIO_FX)) {
        if (desc->audio_fn == nullptr) continue;
        AudioOp op;
        op.id = (desc->builtin ? "builtin:" : "plugin:") + desc->id;
        op.label = desc->name;
        op.group = desc->builtin ? "Effects" : "Plug-ins";
        for (const XER_ParamDesc& p : desc->params) {
            op.params.push_back(FromRegistry(p));
        }
        op.run = [id = op.id](Pcm& p, const Params& v, const Ctx&,
                              std::string* e) {
            return ApplyRegistryFx(p, id, v, e);
        };
        ops.push_back(std::move(op));
    }
    return ops;
}

}  // namespace

const std::vector<AudioOp>& AudioOps() {
    static const std::vector<AudioOp> kOps = BuildOps();
    return kOps;
}

const AudioOp* FindAudioOp(const std::string& id) {
    for (const AudioOp& op : AudioOps()) {
        if (op.id == id) return &op;
    }
    return nullptr;
}

std::vector<float> DefaultParams(const AudioOp& op) {
    std::vector<float> out;
    for (const AudioOpParam& p : op.params) out.push_back(p.value);
    return out;
}

}  // namespace XER::VideoEditor::AudioEdit
