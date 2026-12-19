#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio/effects_rack/fx_dynamics_compressor.h"
#include "audio/effects_rack/fx_dynamics_expander.h"
#include "audio/effects_rack/fx_dynamics_gate.h"
#include "audio/effects_rack/fx_distortion_bitcrush.h"
#include "audio/effects_rack/fx_distortion_tube.h"
#include "audio/effects_rack/fx_eq_graphic.h"
#include "audio/effects_rack/fx_eq_parametric.h"
#include "audio/effects_rack/fx_mod_chorus.h"
#include "audio/effects_rack/fx_mod_extra.h"
#include "audio/effects_rack/fx_mod_flanger.h"
#include "audio/effects_rack/fx_mod_phaser.h"
#include "audio/effects_rack/fx_pitch_auto_tune_correct.h"
#include "audio/effects_rack/fx_reverb_algorithmic.h"

namespace XER::AndroidAudio {

// Channel-safe realtime wrapper around the public XER::Audio::FX classes.
// Every instance processes one mono block chain; XerEffectChain deinterleaves
// and reinterleaves multichannel audio around those XER processors.
class XerEffectChain {
public:
    XerEffectChain();

    bool Prepare(int sample_rate, int channels);
    void Reset();

    bool SetEffectEnabled(const std::string& effect_name, bool enabled);
    bool IsEffectEnabled(const std::string& effect_name) const;
    bool SetEffectParameter(const std::string& effect_name, const std::string& parameter, float value);

    bool ConfigureChainSpec(const std::string& chain_spec, std::string* error);

    // In-place interleaved processing. frame_count is the number of frames,
    // not the number of individual samples.
    bool ProcessInterleaved(float* samples, size_t frame_count);

    static std::vector<std::string> SupportedEffects();
    static std::string CanonicalEffectName(std::string name);

private:
    struct MonoChain {
        XER::Audio::FX::DynamicsCompressor compressor;
        XER::Audio::FX::ModChorus chorus;
        XER::Audio::FX::ModFlanger flanger;
        XER::Audio::FX::ModTremolo tremolo;
        XER::Audio::FX::ReverbAlgorithmic reverb;
        XER::Audio::FX::DistortionTube distortion;
        XER::Audio::FX::DistortionBitcrush bitcrush;
        XER::Audio::FX::DynamicsGate gate;
        XER::Audio::FX::DynamicsExpander expander;
        XER::Audio::FX::ModPhaser phaser;
        XER::Audio::FX::GraphicEQ graphic_eq;
        XER::Audio::FX::ParametricEQ parametric_eq;
        XER::Audio::FX::AutoTuneCorrectPitch auto_tune;

        bool prepared = false;
        float sample_rate = 44100.0f;
        bool compressor_enabled = false;
        bool chorus_enabled = false;
        bool flanger_enabled = false;
        bool tremolo_enabled = false;
        bool reverb_enabled = false;
        bool distortion_enabled = false;
        bool bitcrush_enabled = false;
        bool gate_enabled = false;
        bool expander_enabled = false;
        bool phaser_enabled = false;
        bool graphic_eq_enabled = false;
        bool parametric_eq_enabled = false;
        bool auto_tune_enabled = false;

        bool Prepare(float sample_rate);
        bool Process(const float* input, size_t frames, float* output);
    };

    bool ApplyToAll(const std::string& effect_name, bool enabled);
    bool ApplyParameter(MonoChain& chain, const std::string& effect_name,
                        const std::string& parameter, float value);

    int sample_rate_ = 44100;
    int channels_ = 1;
    std::vector<std::unique_ptr<MonoChain>> chains_;
    std::map<std::string, bool> enabled_config_;
    std::map<std::string, float> parameter_config_;
    std::vector<std::vector<float>> channel_input_;
    std::vector<std::vector<float>> channel_output_;
    mutable std::mutex mutex_;
};

}  // namespace XER::AndroidAudio
