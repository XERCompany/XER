#include "xer_voice_transform.h"

#include <algorithm>
#include <cctype>
#include <vector>

#include "audio/effects_rack/fx_voice_transformer.h"
#include "xer_audio_file.h"

namespace XER::AndroidAudio {
namespace {

std::string Lowercase(std::string value) {
	for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return value;
}

void SetError(std::string* error, const std::string& value) {
	if (error != nullptr) *error = value;
}

bool ParsePreset(const std::string& name, XER::Audio::FX::VoiceTransformPreset* preset) {
	if (preset == nullptr) return false;
	const std::string normalized = Lowercase(name);
	using XER::Audio::FX::VoiceTransformPreset;
	if (normalized == "clean") *preset = VoiceTransformPreset::Clean;
	else if (normalized == "chipmunk") *preset = VoiceTransformPreset::Chipmunk;
	else if (normalized == "helium") *preset = VoiceTransformPreset::Helium;
	else if (normalized == "deep") *preset = VoiceTransformPreset::Deep;
	else if (normalized == "demon") *preset = VoiceTransformPreset::Demon;
	else if (normalized == "robot") *preset = VoiceTransformPreset::Robot;
	else if (normalized == "alien") *preset = VoiceTransformPreset::Alien;
	else if (normalized == "radio") *preset = VoiceTransformPreset::Radio;
	else if (normalized == "megaphone") *preset = VoiceTransformPreset::Megaphone;
	else if (normalized == "whisper") *preset = VoiceTransformPreset::Whisper;
	else return false;
	return true;
}

}  // namespace

std::string SupportedVoicePresets() {
	return "clean;chipmunk;helium;deep;demon;robot;alien;radio;megaphone;whisper";
}

bool ApplyVoiceTransformToFile(
	const std::string& input_path,
	const std::string& output_path,
	const std::string& preset_name,
	std::string* error) {
	XER::Audio::FX::VoiceTransformPreset preset;
	if (!ParsePreset(preset_name, &preset)) {
		SetError(error, "unsupported voice preset: " + preset_name);
		return false;
	}
	AudioBuffer audio;
	if (!LoadAudioFile(input_path, &audio, error)) return false;
	const size_t frames = audio.FrameCount();
	const size_t channels = static_cast<size_t>(std::max(1, audio.channels));
	if (frames == 0) {
		SetError(error, "input audio is empty");
		return false;
	}

	constexpr size_t kBlockFrames = 512;
	std::vector<std::vector<float>> planar(channels, std::vector<float>(frames, 0.0f));
	for (size_t frame = 0; frame < frames; ++frame) {
		for (size_t channel = 0; channel < channels; ++channel) {
			planar[channel][frame] = audio.samples[frame * channels + channel];
		}
	}

	for (size_t channel = 0; channel < channels; ++channel) {
		XER::Audio::FX::FxVoiceTransformer transformer;
		if (!transformer.Initialize(static_cast<float>(audio.sample_rate), kBlockFrames)) {
			SetError(error, "failed to initialize XER voice transformer");
			return false;
		}
		transformer.SetPreset(preset);
		for (size_t offset = 0; offset < frames; offset += kBlockFrames) {
			const size_t block = std::min(kBlockFrames, frames - offset);
			if (!transformer.ProcessBlock(planar[channel].data() + offset, block, planar[channel].data() + offset)) {
				SetError(error, "XER voice transform failed at frame " + std::to_string(offset));
				return false;
			}
		}
	}

	for (size_t frame = 0; frame < frames; ++frame) {
		for (size_t channel = 0; channel < channels; ++channel) {
			audio.samples[frame * channels + channel] = planar[channel][frame];
		}
	}
	return SaveAudioFile(output_path, audio, error);
}

}  // namespace XER::AndroidAudio
