#include "xer_effect_chain.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace XER::AndroidAudio {
namespace {

std::string NormalizeToken(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    value.erase(std::remove_if(value.begin(), value.end(), [](char ch) {
        return ch == '-' || ch == '_' || ch == ' ';
    }), value.end());
    return value;
}

std::vector<std::string> Split(const std::string& text, char delimiter) {
    std::vector<std::string> result;
    std::string current;
    std::istringstream stream(text);
    while (std::getline(stream, current, delimiter)) {
        const size_t begin = current.find_first_not_of(" \t\r\n");
        const size_t end = current.find_last_not_of(" \t\r\n");
        if (begin != std::string::npos) {
            result.push_back(current.substr(begin, end - begin + 1));
        }
    }
    return result;
}

float ClampFloat(float value, float lo, float hi) {
    return std::max(lo, std::min(value, hi));
}

}  // namespace

XerEffectChain::XerEffectChain() = default;

bool XerEffectChain::MonoChain::Prepare(float sample_rate) {
    this->sample_rate = sample_rate;
    compressor.SetSampleRate(sample_rate);
    compressor.SetThresholdDb(-14.0f);
    compressor.SetRatio(3.0f);
    compressor.SetAttackMs(8.0f);
    compressor.SetReleaseMs(80.0f);

    const size_t modulation_delay = static_cast<size_t>(sample_rate * 0.12f);
    if (!chorus.Initialize(sample_rate, modulation_delay)) return false;
    chorus.SetRateHz(0.8f);
    chorus.SetDepthSamples(sample_rate * 0.006f);
    chorus.SetMix(0.45f);

    if (!flanger.Initialize(sample_rate, modulation_delay)) return false;
    flanger.SetRateHz(0.35f);
    flanger.SetDepthSamples(sample_rate * 0.003f);
    flanger.SetFeedback(0.35f);
    flanger.SetMix(0.5f);

    if (!tremolo.Initialize(sample_rate)) return false;
    tremolo.SetRateHz(4.5f);
    tremolo.SetDepth(0.55f);
    tremolo.SetMix(1.0f);

    if (!reverb.Initialize(sample_rate, static_cast<size_t>(sample_rate))) return false;
    reverb.SetRoomSize(0.55f);
    reverb.SetDamping(0.35f);
    reverb.SetMix(0.32f);

    distortion.SetDrive(2.0f);
    distortion.SetOutputGain(0.8f);
    bitcrush.SetBitDepth(10);
    bitcrush.SetDownsampleFactor(2);
    gate.SetThresholdDb(-46.0f);
    gate.SetHoldSamples(static_cast<size_t>(sample_rate * 0.025f));
    expander.SetThresholdDb(-42.0f);
    expander.SetRatio(1.8f);
    expander.SetRangeDb(18.0f);
    if (!phaser.Initialize(sample_rate, 4)) return false;
    phaser.SetRateHz(0.45f);
    phaser.SetDepth(0.62f);
    phaser.SetFeedback(0.25f);
    phaser.SetMix(0.5f);

    static const std::vector<float> kGraphicBands = {
        31.0f, 62.0f, 125.0f, 250.0f, 500.0f,
        1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
    };
    if (!graphic_eq.Initialize(sample_rate, kGraphicBands)) return false;

    if (!parametric_eq.Initialize(sample_rate, 3)) return false;
    parametric_eq.SetBand(0, XER::Audio::FX::ParametricBand{120.0f, 0.9f, 0.0f, true});
    parametric_eq.SetBand(1, XER::Audio::FX::ParametricBand{1000.0f, 1.0f, 0.0f, true});
    parametric_eq.SetBand(2, XER::Audio::FX::ParametricBand{6500.0f, 0.9f, 0.0f, true});

    if (!auto_tune.Initialize(sample_rate, 4096)) return false;

    prepared = true;
    return true;
}

bool XerEffectChain::MonoChain::Process(const float* input, size_t frames, float* output) {
    if (!prepared || input == nullptr || output == nullptr || frames == 0) {
        return false;
    }

    std::vector<float> stage_a(input, input + frames);
    std::vector<float> stage_b(frames, 0.0f);
    const float* current_input = stage_a.data();
    float* current_output = stage_b.data();
    bool output_in_b = true;

    auto run = [&](auto& effect) {
        if (!effect.ProcessBlock(current_input, frames, current_output)) {
            return false;
        }
        current_input = current_output;
        current_output = output_in_b ? stage_a.data() : stage_b.data();
        output_in_b = !output_in_b;
        return true;
    };

    // The order mirrors a conventional insert chain: tone shaping first,
    // pitch/dynamics, modulation, then time-based effects.
    if (graphic_eq_enabled && !run(graphic_eq)) return false;
    if (parametric_eq_enabled && !run(parametric_eq)) return false;
    if (bitcrush_enabled && !run(bitcrush)) return false;
    if (distortion_enabled && !run(distortion)) return false;
    if (auto_tune_enabled && !run(auto_tune)) return false;
    if (gate_enabled && !run(gate)) return false;
    if (expander_enabled && !run(expander)) return false;
    if (compressor_enabled && !run(compressor)) return false;
    if (tremolo_enabled && !run(tremolo)) return false;
    if (phaser_enabled && !run(phaser)) return false;
    if (chorus_enabled && !run(chorus)) return false;
    if (flanger_enabled && !run(flanger)) return false;
    if (reverb_enabled && !run(reverb)) return false;

    if (current_input != output) {
        std::copy(current_input, current_input + frames, output);
    }
    for (size_t index = 0; index < frames; ++index) {
        output[index] = ClampFloat(output[index], -1.0f, 1.0f);
    }
    return true;
}

std::vector<std::string> XerEffectChain::SupportedEffects() {
    return {
        "compressor", "chorus", "flanger", "tremolo", "reverb",
        "distortion", "bitcrush", "gate", "expander", "phaser",
        "graphic_eq", "parametric_eq", "autotune"
    };
}

std::string XerEffectChain::CanonicalEffectName(std::string name) {
    const std::string normalized = NormalizeToken(std::move(name));
    if (normalized == "comp" || normalized == "dynamicscompressor") return "compressor";
    if (normalized == "modchorus") return "chorus";
    if (normalized == "modflanger") return "flanger";
    if (normalized == "modtremolo") return "tremolo";
    if (normalized == "reverbalgorithmic") return "reverb";
    if (normalized == "tube" || normalized == "distortiontube") return "distortion";
    if (normalized == "bitcrusher" || normalized == "distortionbitcrush") return "bitcrush";
    if (normalized == "noisegate" || normalized == "dynamicsgate") return "gate";
    if (normalized == "dynamicsexpander") return "expander";
    if (normalized == "modphaser") return "phaser";
    if (normalized == "eq" || normalized == "graphiceq" || normalized == "eqgraphic") return "graphic_eq";
    if (normalized == "parametriceq" || normalized == "eqparametric") return "parametric_eq";
    if (normalized == "pitch" || normalized == "autotunecorrectpitch" || normalized == "correctpitch") return "autotune";
    return normalized;
}

bool XerEffectChain::Prepare(int sample_rate, int channels) {
    if (sample_rate <= 0 || channels <= 0 || channels > 8) {
        return false;
    }
    std::lock_guard lock(mutex_);
    sample_rate_ = sample_rate;
    channels_ = channels;
    chains_.clear();
    chains_.reserve(static_cast<size_t>(channels));
    for (int channel = 0; channel < channels; ++channel) {
        auto chain = std::make_unique<MonoChain>();
        if (!chain->Prepare(static_cast<float>(sample_rate))) {
            chains_.clear();
            return false;
        }
        chains_.push_back(std::move(chain));
    }
    channel_input_.assign(static_cast<size_t>(channels), {});
    channel_output_.assign(static_cast<size_t>(channels), {});

    // Reapply UI/offline configuration after a sample-rate or channel-count
    // rebuild. The per-channel processor objects own DSP state, while these
    // maps own user intent and therefore survive Prepare().
    for (const auto& [effect, enabled] : enabled_config_) {
        ApplyToAll(effect, enabled);
    }
    for (const auto& [key, value] : parameter_config_) {
        const size_t dot = key.find('.');
        if (dot == std::string::npos) continue;
        const std::string effect = key.substr(0, dot);
        const std::string parameter = key.substr(dot + 1);
        for (auto& chain : chains_) {
            ApplyParameter(*chain, effect, parameter, value);
        }
    }
    return true;
}

void XerEffectChain::Reset() {
    std::lock_guard lock(mutex_);
    const int sample_rate = sample_rate_;
    const int channels = channels_;
    chains_.clear();
    chains_.reserve(static_cast<size_t>(channels));
    for (int channel = 0; channel < channels; ++channel) {
        auto chain = std::make_unique<MonoChain>();
        chain->Prepare(static_cast<float>(sample_rate));
        chains_.push_back(std::move(chain));
    }
    for (const auto& [effect, enabled] : enabled_config_) {
        ApplyToAll(effect, enabled);
    }
    for (const auto& [key, value] : parameter_config_) {
        const size_t dot = key.find('.');
        if (dot == std::string::npos) continue;
        for (auto& chain : chains_) {
            ApplyParameter(*chain, key.substr(0, dot), key.substr(dot + 1), value);
        }
    }
}

bool XerEffectChain::ApplyToAll(const std::string& effect_name, bool enabled) {
    const std::string canonical = CanonicalEffectName(effect_name);
    bool recognized = true;
    for (auto& chain_ptr : chains_) {
        MonoChain& chain = *chain_ptr;
        if (canonical == "compressor") chain.compressor_enabled = enabled;
        else if (canonical == "chorus") chain.chorus_enabled = enabled;
        else if (canonical == "flanger") chain.flanger_enabled = enabled;
        else if (canonical == "tremolo") chain.tremolo_enabled = enabled;
        else if (canonical == "reverb") chain.reverb_enabled = enabled;
        else if (canonical == "distortion") chain.distortion_enabled = enabled;
        else if (canonical == "bitcrush") chain.bitcrush_enabled = enabled;
        else if (canonical == "gate") chain.gate_enabled = enabled;
        else if (canonical == "expander") chain.expander_enabled = enabled;
        else if (canonical == "phaser") chain.phaser_enabled = enabled;
        else if (canonical == "graphic_eq") chain.graphic_eq_enabled = enabled;
        else if (canonical == "parametric_eq") chain.parametric_eq_enabled = enabled;
        else if (canonical == "autotune") chain.auto_tune_enabled = enabled;
        else recognized = false;
    }
    return recognized;
}

bool XerEffectChain::SetEffectEnabled(const std::string& effect_name, bool enabled) {
    std::lock_guard lock(mutex_);
    const std::string canonical = CanonicalEffectName(effect_name);
    if (!ApplyToAll(canonical, enabled)) return false;
    enabled_config_[canonical] = enabled;
    return true;
}

bool XerEffectChain::IsEffectEnabled(const std::string& effect_name) const {
    std::lock_guard lock(mutex_);
    if (chains_.empty()) return false;
    const std::string canonical = CanonicalEffectName(effect_name);
    const MonoChain& chain = *chains_.front();
    if (canonical == "compressor") return chain.compressor_enabled;
    if (canonical == "chorus") return chain.chorus_enabled;
    if (canonical == "flanger") return chain.flanger_enabled;
    if (canonical == "tremolo") return chain.tremolo_enabled;
    if (canonical == "reverb") return chain.reverb_enabled;
    if (canonical == "distortion") return chain.distortion_enabled;
    if (canonical == "bitcrush") return chain.bitcrush_enabled;
    if (canonical == "gate") return chain.gate_enabled;
    if (canonical == "expander") return chain.expander_enabled;
    if (canonical == "phaser") return chain.phaser_enabled;
    if (canonical == "graphic_eq") return chain.graphic_eq_enabled;
    if (canonical == "parametric_eq") return chain.parametric_eq_enabled;
    if (canonical == "autotune") return chain.auto_tune_enabled;
    return false;
}

bool XerEffectChain::ApplyParameter(MonoChain& chain, const std::string& effect_name,
                                    const std::string& parameter_name, float value) {
    const std::string effect = CanonicalEffectName(effect_name);
    const std::string parameter = NormalizeToken(parameter_name);

    if (effect == "compressor") {
        if (parameter == "threshold" || parameter == "thresholddb") chain.compressor.SetThresholdDb(value);
        else if (parameter == "ratio") chain.compressor.SetRatio(value);
        else if (parameter == "attack" || parameter == "attackms") chain.compressor.SetAttackMs(value);
        else if (parameter == "release" || parameter == "releasems") chain.compressor.SetReleaseMs(value);
        else return false;
        return true;
    }
    if (effect == "chorus") {
        if (parameter == "rate" || parameter == "ratehz") chain.chorus.SetRateHz(value);
        else if (parameter == "depth" || parameter == "depthsamples") chain.chorus.SetDepthSamples(value);
        else if (parameter == "depthms") chain.chorus.SetDepthSamples(chain.sample_rate * value * 0.001f);
        else if (parameter == "mix") chain.chorus.SetMix(ClampFloat(value, 0.0f, 1.0f));
        else return false;
        return true;
    }
    if (effect == "flanger") {
        if (parameter == "rate" || parameter == "ratehz") chain.flanger.SetRateHz(value);
        else if (parameter == "depth" || parameter == "depthsamples") chain.flanger.SetDepthSamples(value);
        else if (parameter == "depthms") chain.flanger.SetDepthSamples(chain.sample_rate * value * 0.001f);
        else if (parameter == "feedback") chain.flanger.SetFeedback(ClampFloat(value, 0.0f, 0.95f));
        else if (parameter == "mix") chain.flanger.SetMix(ClampFloat(value, 0.0f, 1.0f));
        else return false;
        return true;
    }
    if (effect == "tremolo") {
        if (parameter == "rate" || parameter == "ratehz") chain.tremolo.SetRateHz(value);
        else if (parameter == "depth") chain.tremolo.SetDepth(ClampFloat(value, 0.0f, 1.0f));
        else if (parameter == "mix") chain.tremolo.SetMix(ClampFloat(value, 0.0f, 1.0f));
        else return false;
        return true;
    }
    if (effect == "reverb") {
        if (parameter == "room" || parameter == "roomsize") chain.reverb.SetRoomSize(ClampFloat(value, 0.0f, 1.0f));
        else if (parameter == "damping") chain.reverb.SetDamping(ClampFloat(value, 0.0f, 1.0f));
        else if (parameter == "mix") chain.reverb.SetMix(ClampFloat(value, 0.0f, 1.0f));
        else return false;
        return true;
    }
    if (effect == "distortion") {
        if (parameter == "drive") chain.distortion.SetDrive(value);
        else if (parameter == "gain" || parameter == "outputgain") chain.distortion.SetOutputGain(value);
        else return false;
        return true;
    }
    if (effect == "bitcrush") {
        if (parameter == "bits" || parameter == "bitdepth") chain.bitcrush.SetBitDepth(static_cast<int>(value));
        else if (parameter == "downsample" || parameter == "downsamplefactor") chain.bitcrush.SetDownsampleFactor(static_cast<int>(value));
        else return false;
        return true;
    }
    if (effect == "gate") {
        if (parameter == "threshold" || parameter == "thresholddb") chain.gate.SetThresholdDb(value);
        else if (parameter == "hold" || parameter == "holdsamples") chain.gate.SetHoldSamples(static_cast<size_t>(std::max(0.0f, value)));
        else return false;
        return true;
    }
    if (effect == "expander") {
        if (parameter == "threshold" || parameter == "thresholddb") chain.expander.SetThresholdDb(value);
        else if (parameter == "ratio") chain.expander.SetRatio(value);
        else if (parameter == "range" || parameter == "rangedb") chain.expander.SetRangeDb(value);
        else return false;
        return true;
    }
    if (effect == "phaser") {
        if (parameter == "rate" || parameter == "ratehz") chain.phaser.SetRateHz(value);
        else if (parameter == "depth") chain.phaser.SetDepth(ClampFloat(value, 0.0f, 1.0f));
        else if (parameter == "feedback") chain.phaser.SetFeedback(ClampFloat(value, 0.0f, 0.95f));
        else if (parameter == "mix") chain.phaser.SetMix(ClampFloat(value, 0.0f, 1.0f));
        else return false;
        return true;
    }
    if (effect == "graphic_eq") {
        if (parameter.rfind("band", 0) == 0 && parameter.size() > 4) {
            const int band = std::atoi(parameter.c_str() + 4);
            chain.graphic_eq.SetBandGainDb(static_cast<size_t>(band), value);
            return true;
        }
        if (parameter == "gain" || parameter == "gaindb") {
            for (size_t band = 0; band < 10; ++band) chain.graphic_eq.SetBandGainDb(band, value);
            return true;
        }
        return false;
    }
    if (effect == "parametric_eq") {
        XER::Audio::FX::ParametricBand band = chain.parametric_eq.GetBand(1);
        if (parameter == "frequency" || parameter == "freq") band.frequency = value;
        else if (parameter == "q") band.q = std::max(0.05f, value);
        else if (parameter == "gain" || parameter == "gaindb") band.gain_db = value;
        else return false;
        return chain.parametric_eq.SetBand(1, band);
    }
    if (effect == "autotune") {
        if (parameter == "amount" || parameter == "correctionamount") chain.auto_tune.SetCorrectionAmount(value);
        else if (parameter == "speed" || parameter == "correctionspeed") chain.auto_tune.SetCorrectionSpeed(value);
        else if (parameter == "retune" || parameter == "retunespeedms") chain.auto_tune.SetRetuneSpeedMs(value);
        else if (parameter == "humanize") chain.auto_tune.SetHumanize(value);
        else if (parameter == "presence" || parameter == "presencedb") chain.auto_tune.SetPresenceDb(value);
        else if (parameter == "mix" || parameter == "wetmix") chain.auto_tune.SetWetMix(value);
        else return false;
        return true;
    }
    return false;
}

bool XerEffectChain::SetEffectParameter(const std::string& effect_name,
                                        const std::string& parameter, float value) {
    std::lock_guard lock(mutex_);
    bool applied = false;
    for (auto& chain : chains_) {
        applied = ApplyParameter(*chain, effect_name, parameter, value) || applied;
    }
    if (applied || chains_.empty()) {
        // Parameter intent must survive Prepare(): before the first audio file
        // is loaded there are no per-channel DSP objects to apply it to yet.
        const std::string effect = CanonicalEffectName(effect_name);
        parameter_config_[effect + "." + NormalizeToken(parameter)] = value;
        return true;
    }
    return false;
}

bool XerEffectChain::ConfigureChainSpec(const std::string& chain_spec, std::string* error) {
    std::lock_guard lock(mutex_);
    enabled_config_.clear();
    parameter_config_.clear();
    for (const std::string& effect : SupportedEffects()) {
        ApplyToAll(effect, false);
    }

    bool any = false;
    for (const std::string& item : Split(chain_spec, ';')) {
        const size_t colon = item.find(':');
        const std::string effect_name = CanonicalEffectName(item.substr(0, colon));
        if (!ApplyToAll(effect_name, true)) {
            if (error != nullptr) *error = "unknown effect in chain: " + effect_name;
            return false;
        }
        enabled_config_[effect_name] = true;
        any = true;

        if (colon != std::string::npos) {
            for (const std::string& assignment : Split(item.substr(colon + 1), ',')) {
                const size_t equals = assignment.find('=');
                if (equals == std::string::npos) continue;
                const std::string parameter = assignment.substr(0, equals);
                const float value = std::strtof(assignment.substr(equals + 1).c_str(), nullptr);
                bool applied = false;
                for (auto& chain : chains_) {
                    applied = ApplyParameter(*chain, effect_name, parameter, value) || applied;
                }
                if (!applied) {
                    if (error != nullptr) *error = "unknown parameter in chain: " + assignment;
                    return false;
                }
                parameter_config_[effect_name + "." + NormalizeToken(parameter)] = value;
            }
        }
    }
    if (!any && error != nullptr) {
        *error = "empty effect chain";
    }
    return any;
}

bool XerEffectChain::ProcessInterleaved(float* samples, size_t frame_count) {
    if (samples == nullptr || frame_count == 0) {
        return false;
    }
    std::lock_guard lock(mutex_);
    if (chains_.empty() || channels_ <= 0) {
        return false;
    }

    for (int channel = 0; channel < channels_; ++channel) {
        channel_input_[static_cast<size_t>(channel)].assign(frame_count, 0.0f);
        channel_output_[static_cast<size_t>(channel)].assign(frame_count, 0.0f);
    }
    for (size_t frame = 0; frame < frame_count; ++frame) {
        for (int channel = 0; channel < channels_; ++channel) {
            channel_input_[static_cast<size_t>(channel)][frame] =
                samples[frame * static_cast<size_t>(channels_) + static_cast<size_t>(channel)];
        }
    }
    for (int channel = 0; channel < channels_; ++channel) {
        if (!chains_[static_cast<size_t>(channel)]->Process(
                channel_input_[static_cast<size_t>(channel)].data(), frame_count,
                channel_output_[static_cast<size_t>(channel)].data())) {
            return false;
        }
    }
    for (size_t frame = 0; frame < frame_count; ++frame) {
        for (int channel = 0; channel < channels_; ++channel) {
            samples[frame * static_cast<size_t>(channels_) + static_cast<size_t>(channel)] =
                channel_output_[static_cast<size_t>(channel)][frame];
        }
    }
    return true;
}

}  // namespace XER::AndroidAudio
