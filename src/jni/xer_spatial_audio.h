#pragma once

#include <string>

#include "audio/spatial_panorama/spatial_panorama_types.h"

namespace XER::AndroidAudio {

bool ApplySpatialPanoramaToFile(
	const std::string& input_path,
	const std::string& output_path,
	float azimuth_deg,
	float elevation_deg,
	float distance_m,
	const std::string& output_mode,
	std::string* error);

std::string SupportedSpatialModes();
bool ParseSpatialMode(const std::string& name, XER::Audio::Spatial::PanoramaOutputMode* mode);

}  // namespace XER::AndroidAudio
