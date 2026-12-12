#pragma once

#include <string>

namespace XER::AndroidAudio {

bool ApplyVoiceTransformToFile(
	const std::string& input_path,
	const std::string& output_path,
	const std::string& preset,
	std::string* error);

std::string SupportedVoicePresets();

}  // namespace XER::AndroidAudio
