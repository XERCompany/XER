#include "xer_fx_lab.h"

#include <algorithm>

#include "xer_audio_file.h"
#include "xer_effect_chain.h"

namespace XER::AndroidAudio {

bool ApplyEffectChainToFile(const std::string& input_path,
                            const std::string& output_path,
                            const std::string& chain_spec,
                            std::string* error) {
    AudioBuffer audio;
    if (!LoadAudioFile(input_path, &audio, error)) {
        return false;
    }

    XerEffectChain chain;
    if (!chain.Prepare(audio.sample_rate, audio.channels)) {
        if (error != nullptr) *error = "failed to initialize XER effect chain";
        return false;
    }
    if (!chain.ConfigureChainSpec(chain_spec, error)) {
        return false;
    }

    constexpr size_t kBlockFrames = 512;
    const size_t channels = static_cast<size_t>(audio.channels);
    const size_t frames = audio.FrameCount();
    for (size_t offset = 0; offset < frames; offset += kBlockFrames) {
        const size_t block = std::min(kBlockFrames, frames - offset);
        if (!chain.ProcessInterleaved(audio.samples.data() + offset * channels, block)) {
            if (error != nullptr) *error = "XER ProcessBlock failed at frame " + std::to_string(offset);
            return false;
        }
    }

    return SaveAudioFile(output_path, audio, error);
}

}  // namespace XER::AndroidAudio
