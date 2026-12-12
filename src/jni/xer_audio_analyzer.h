#pragma once

#include <string>

#include "xer_audio_types.h"

namespace XER::AndroidAudio {

bool AnalyzeAudioBuffer(const AudioBuffer& audio, AudioProbeReport* report, std::string* error);
bool AnalyzeAudioFile(const std::string& path, AudioProbeReport* report, std::string* error);
std::string FormatProbeReport(const std::string& path, const AudioProbeReport& report);

}  // namespace XER::AndroidAudio
