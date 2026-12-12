#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "xer_audio_types.h"

namespace XER::AndroidAudio {

// File decoding/encoding is deliberately routed through XER::Audio::CodecIO.
// WAV is fully self-contained in XER. MP3/OGG use the XER codec wrappers and
// are available when their ffmpeg/lame backend was built through xer_sync_dev.
bool LoadAudioFile(const std::string& path, AudioBuffer* output, std::string* error);
bool SaveAudioFile(const std::string& path, const AudioBuffer& audio, std::string* error);
bool ConvertAudioFile(const std::string& input_path, const std::string& output_path, std::string* error);

std::string LowercaseExtension(const std::string& path);
bool ReadBinaryFile(const std::string& path, std::vector<uint8_t>* output, std::string* error);
bool WriteBinaryFile(const std::string& path, const std::vector<uint8_t>& bytes, std::string* error);

}  // namespace XER::AndroidAudio
