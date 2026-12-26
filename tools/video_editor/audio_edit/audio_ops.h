// The Audio Editor's operation catalog: one table of named operations
// with ranged parameters behind the panel, the command palette and the
// tests. Editor DSP (audio_dsp.h) comes first, then every audio effect in
// the plug-in registry, which includes third-party DLLs.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "audio_edit/audio_document.h"
#include "audio_edit/audio_dsp.h"

namespace XER::VideoEditor::AudioEdit {

struct AudioOpParam {
    std::string id;
    std::string label;
    float min = 0.0f;
    float max = 1.0f;
    float value = 0.0f;
    std::string unit;
    // Non-empty turns the parameter into a pick list; the value is the
    // option index.
    std::vector<std::string> options;
};

struct AudioOpContext {
    const NoiseProfile* noise = nullptr;
};

struct AudioOp {
    std::string id;
    std::string label;
    std::string group;
    std::string help;
    std::vector<AudioOpParam> params;
    std::function<bool(Pcm&, const std::vector<float>&,
                       const AudioOpContext&, std::string*)>
        run;
};

const std::vector<AudioOp>& AudioOps();
const AudioOp* FindAudioOp(const std::string& id);
std::vector<float> DefaultParams(const AudioOp& op);

}  // namespace XER::VideoEditor::AudioEdit
