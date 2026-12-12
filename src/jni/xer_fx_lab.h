#pragma once

#include <string>

namespace XER::AndroidAudio {

// Offline file-to-file processing through XerEffectChain. chain_spec format:
//   "compressor;chorus:rate=0.8,mix=0.4;reverb:room=0.7"
bool ApplyEffectChainToFile(const std::string& input_path,
                            const std::string& output_path,
                            const std::string& chain_spec,
                            std::string* error);

}  // namespace XER::AndroidAudio
